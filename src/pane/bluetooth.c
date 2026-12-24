/* pane/bluetooth.c: panel de Bluetooth: buscar, emparejar y conectar */
#include "pane/pane.h"

static int bt_connected(sd_bus_message *m, void *u, sd_bus_error *e);

/* ================= Bluetooth (BlueZ por D-Bus) ================= */
static int bt_read(BtDev *dv, int max, bool *powered) {
  sd_bus_message *m = NULL;
  int n = 0;
  P.adapter[0] = 0;
  *powered = false;
  if (sd_bus_call_method(G.sys, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL, &m, "") < 0) return -1;
  for (const char *path = NULL; bus_next(m, "oa{sa{sv}}", &path);) {
    BtDev cur = {.battery = -1};
    bool is_dev = false;
    snprintf(cur.path, sizeof cur.path, "%s", path);
    for (const char *iface = NULL; bus_next(m, "sa{sv}", &iface);) {
      bool ad = !strcmp(iface, "org.bluez.Adapter1"), dev = !strcmp(iface, "org.bluez.Device1"), bat = !strcmp(iface, "org.bluez.Battery1");
      if (ad && !P.adapter[0]) snprintf(P.adapter, sizeof P.adapter, "%s", path);
      is_dev |= dev;
      for (const char *k = NULL; bus_next(m, "sv", &k);) {
        if (ad && !strcmp(k, "Powered")) *powered = bus_int(m, "b", 0);
        else if (dev && !strcmp(k, "Alias")) bus_copy(m, cur.name, sizeof cur.name);
        else if (dev && !strcmp(k, "Icon")) bus_copy(m, cur.icon, sizeof cur.icon);
        else if (dev && !strcmp(k, "Paired")) cur.paired = bus_int(m, "b", 0);
        else if (dev && !strcmp(k, "Connected")) cur.connected = bus_int(m, "b", 0);
        else if (bat && !strcmp(k, "Percentage")) cur.battery = bus_int(m, "y", -1);
      }
    }
    if (is_dev && n < max && cur.name[0]) dv[n++] = cur;
    else if (!is_dev && cur.battery >= 0) /* Battery1 puede venir en el mismo objeto que Device1 */
      for (int i = 0; i < n; i++) if (!strcmp(dv[i].path, cur.path)) dv[i].battery = cur.battery;
  }
  sd_bus_message_unref(m);
  return n;
}
bool bt_shown_on; /* para la altura: apagado o sin adaptador no hay lista que esperar */
void bt_rows(void) {
  BtDev dv[24];
  bool on = false;
  int n = bt_read(dv, 24, &on);
  bt_shown_on = n >= 0 && P.adapter[0] && on;
  if (n < 0 || !P.adapter[0]) { row_add(R_TITLE, 0, "Bluetooth", NULL); row_add(R_TEXT, 0, "No Bluetooth adapter", NULL); return; }
  row_add(R_TOGGLE, 1, "Bluetooth", NULL)->on = on;
  if (P.status[0]) row_add(R_TEXT, 0, P.status, NULL);
  row_add(R_SEP, 0, NULL, NULL);
  if (!on) { row_add(R_TEXT, 0, "Bluetooth is off", NULL); row_add(R_LINK, 900, "Bluetooth settings", NULL); return; }
  /* conectados primero, luego emparejados, luego el resto */
  for (int pass = 0; pass < 3; pass++)
    for (int i = 0; i < n; i++) {
      int rank = dv[i].connected ? 0 : dv[i].paired ? 1 : 2;
      if (rank != pass) continue;
      if (rank == 2 && strlen(dv[i].name) == 17 && dv[i].name[2] == '-' && dv[i].name[5] == '-') continue; /* sin nombre */
      char sub[96];
      if (dv[i].connected && dv[i].battery >= 0) snprintf(sub, sizeof sub, "Connected · battery %d%%", dv[i].battery);
      else snprintf(sub, sizeof sub, "%s",
          dv[i].connected ? "Connected · click to disconnect" : dv[i].paired ? "Paired · click to connect" : "Click to pair");
      if (dv[i].connected && dv[i].paired && !P.bt_checked) bt_ensure(dv[i].path);
      Row *r = row_add(R_ITEM, 100 + i, dv[i].name, sub);
      r->on = dv[i].connected;
      r->trash = dv[i].paired;
      snprintf(r->icon, sizeof r->icon, "%s", dv[i].icon[0] ? dv[i].icon : "bluetooth-symbolic");
      snprintf(r->data, sizeof r->data, "%s", dv[i].path);
      r->val = dv[i].connected ? 2 : dv[i].paired ? 1 : 0;
    }
  row_add(R_BUTTON, 2, P.scan_timer ? "Searching..." : "Search for devices", NULL);
  P.bt_checked = true;
  row_add(R_LINK, 900, "Bluetooth settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
static int bt_done(sd_bus_message *m, void *u, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  pane_say(err ? "Could not do it" : (const char *)u);
  return 0;
}
static char bt_path[128], bt_name[96];
/* el resultado tambien como aviso: el panel puede estar cerrado */
static void bt_tell(const char *title, const char *body) { notify_local("Bluetooth", "bluetooth", title, body); }
static int bt_tries;
static int bt_retry(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  bluez(bt_path, "Device1", "Connect", bt_connected, u, "");
  return 0;
}
static int bt_connected(sd_bus_message *m, void *u, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (!err || sd_bus_error_has_name(err, "org.bluez.Error.AlreadyConnected")) {
    pane_say("Connected");
    return 0;
  }
  /* recien emparejados (o recien sacados del estuche) muchos audifonos rechazan el primer intento: reintentar */
  const char *msg = err->message ? err->message : "";
  if (++bt_tries < 5 && (sd_bus_error_has_name(err, "org.bluez.Error.InProgress") || sd_bus_error_has_name(err, "org.bluez.Error.Failed") ||
                         strstr(msg, "busy") || strstr(msg, "socket") || strstr(msg, "refused") || strstr(msg, "page-timeout"))) {
    pane_say("Connecting...");
    timer_after(4000, bt_retry, u);
    return 0;
  }
  /* llaves viejas (p. ej. se emparejo en otro sistema o se reinicio el audifono): olvidar y volver a emparejar */
  if (u && (strstr(msg, "key") || sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationFailed") ||
            sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationRejected") || strstr(msg, "Permission"))) {
    bluez(P.adapter, "Adapter1", "RemoveDevice", NULL, NULL, "o", (const char *)u);
    pane_say("It needs pairing again: put it in pairing mode and click Search");
    bt_tell(bt_name, "It needs pairing again: put it in pairing mode, open Bluetooth and click Search");
  } else { pane_say("Couldn't connect. Is it turned on and nearby?"); bt_tell(bt_name, "Couldn't connect. Is it turned on, out of its case and nearby?"); }
  return 0;
}
static int bt_paired(sd_bus_message *m, void *u, sd_bus_error *e) {
  /* lo que sigue (confianza, conectar el audio, cambiar la salida, aviso) lo hace screens.c al ver el cambio en BlueZ */
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (err && !sd_bus_error_has_name(err, "org.bluez.Error.AlreadyExists") && !sd_bus_error_has_name(err, "org.bluez.Error.InProgress")) {
    pane_say("Couldn't pair. Put it in pairing mode (usually hold its button) and try again");
    bt_tell(bt_name, "Couldn't pair. Put it in pairing mode (usually hold its button) and try again");
    return 0;
  }
  pane_say("Paired. Connecting...");
  bt_ensure(bt_path);
  return 0;
}
static int bt_scan_tick(sd_event_source *s, uint64_t t, void *u) {
  if (++P.scan_ticks >= 15 || !P.open || P.kind != PANE_BT) {
    bluez(P.adapter, "Adapter1", "StopDiscovery", NULL, NULL, "");
    sd_event_source_unref(P.scan_timer);
    P.scan_timer = NULL;
    if (P.open && P.kind == PANE_BT) pane_rebuild();
    return 0;
  }
  if (P.open && P.kind == PANE_BT) pane_rebuild();
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  sd_event_source_set_time(s, now + 2000000);
  sd_event_source_set_enabled(s, SD_EVENT_ON);
  return 0;
}
static int bt_powered(sd_bus_message *m, void *u, sd_bus_error *e) { if (P.open && P.kind == PANE_BT) pane_rebuild(); return 0; }
void bt_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Bluetooth"); return; }
  if (r->id == 1) {
    bt_power(P.adapter, !r->on, bt_powered);
  } else if (r->id == 2 && !P.scan_timer && P.adapter[0]) {
    bluez_set(P.adapter, "Adapter1", "Pairable", true, NULL);
    bluez(P.adapter, "Adapter1", "StartDiscovery", NULL, NULL, "");
    P.scan_ticks = 0;
    P.scan_timer = timer_after(2000, bt_scan_tick, NULL);
    pane_rebuild();
  } else if (r->id >= 100) {
    snprintf(bt_path, sizeof bt_path, "%s", r->data);
    snprintf(bt_name, sizeof bt_name, "%s", r->text);
    if (part == 1 && r->trash) {
      bluez(P.adapter, "Adapter1", "RemoveDevice", bt_done, "Forgotten", "o", r->data);
      pane_say("Forgetting...");
    } else if (r->val == 2) {
      bluez(r->data, "Device1", "Disconnect", bt_done, "Disconnected", "");
      pane_say("Disconnecting...");
    } else if (r->val == 1) {
      bt_tries = 0;
      bluez(r->data, "Device1", "Connect", bt_connected, bt_path, "");
      pane_say("Connecting...");
    } else {
      /* la busqueda estorba al emparejar; y sin "Pairable" BlueZ no guarda las llaves y luego no reconecta */
      if (P.scan_timer) { sd_event_source_disable_unref(P.scan_timer); P.scan_timer = NULL; }
      bluez(P.adapter, "Adapter1", "StopDiscovery", NULL, NULL, "");
      bluez_set(P.adapter, "Adapter1", "Pairable", true, NULL);
      /* de confianza ANTES de emparejar: al terminar, el audifono abre el audio por su cuenta y BlueZ lo deja
       * pasar sin preguntar (en KDE es la notificacion "Trust this device"; si nadie contesta, el audio se traba) */
      bluez_set(r->data, "Device1", "Trusted", true, NULL);
      sd_bus_message *pm = NULL; /* emparejar puede tardar: hasta 40 s */
      if (sd_bus_message_new_method_call(G.sys, &pm, "org.bluez", r->data, "org.bluez.Device1", "Pair") >= 0) {
        sd_bus_call_async(G.sys, NULL, pm, bt_paired, NULL, 40000000);
        sd_bus_message_unref(pm);
      }
      pane_say("Pairing...");
    }
  }
}
