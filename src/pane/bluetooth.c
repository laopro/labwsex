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
  if (sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") < 0) { sd_bus_message_unref(m); return -1; }
  while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
    const char *path;
    sd_bus_message_read(m, "o", &path);
    BtDev cur = {0};
    bool is_dev = false;
    cur.battery = -1;
    snprintf(cur.path, sizeof cur.path, "%s", path);
    sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
      const char *iface;
      sd_bus_message_read(m, "s", &iface);
      int which = !strcmp(iface, "org.bluez.Adapter1") ? 1 : !strcmp(iface, "org.bluez.Device1") ? 2 : !strcmp(iface, "org.bluez.Battery1") ? 3 : 0;
      if (which == 1 && !P.adapter[0]) snprintf(P.adapter, sizeof P.adapter, "%s", path);
      if (which == 2) is_dev = true;
      sd_bus_message_enter_container(m, 'a', "{sv}");
      while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *k;
        sd_bus_message_read(m, "s", &k);
        const char *sig = NULL;
        sd_bus_message_peek_type(m, NULL, &sig);
        if (which == 1 && !strcmp(k, "Powered") && sig && !strcmp(sig, "b")) {
          int b; sd_bus_message_read(m, "v", "b", &b); *powered = b;
        } else if (which == 2 && (!strcmp(k, "Alias") || !strcmp(k, "Icon")) && sig && !strcmp(sig, "s")) {
          const char *s; sd_bus_message_read(m, "v", "s", &s);
          if (!strcmp(k, "Alias")) snprintf(cur.name, sizeof cur.name, "%s", s);
          else snprintf(cur.icon, sizeof cur.icon, "%s", s);
        } else if (which == 2 && (!strcmp(k, "Paired") || !strcmp(k, "Connected")) && sig && !strcmp(sig, "b")) {
          int b; sd_bus_message_read(m, "v", "b", &b);
          if (!strcmp(k, "Paired")) cur.paired = b; else cur.connected = b;
        } else if (which == 3 && !strcmp(k, "Percentage") && sig && !strcmp(sig, "y")) {
          uint8_t y; sd_bus_message_read(m, "v", "y", &y); cur.battery = y;
        } else sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
      }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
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
      else snprintf(sub, sizeof sub, "%s", dv[i].connected ? "Connected · click to disconnect" : dv[i].paired ? "Paired · click to connect" : "Click to pair");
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
static void bt_tell(const char *title, const char *body) { notify_local("bluetooth", title, body); }
static int bt_tries;
static int bt_retry(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  sd_bus_call_method_async(G.sys, NULL, "org.bluez", bt_path, "org.bluez.Device1", "Connect", bt_connected, u, "");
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
  if (u && (strstr(err->message ? err->message : "", "key") || sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationFailed") ||
            sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationRejected") || strstr(err->message ? err->message : "", "Permission"))) {
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "RemoveDevice", NULL, NULL, "o", (const char *)u);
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
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StopDiscovery", NULL, NULL, "");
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
void bt_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Bluetooth"); return; }
  if (r->id == 1) {
    if (!r->on) { const char *a[] = {"rfkill", "unblock", "bluetooth", NULL}; char *o = run_out(a); free(o); }
    sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Powered", NULL, "b", (int)!r->on);
    pane_rebuild();
  } else if (r->id == 2 && !P.scan_timer && P.adapter[0]) {
    sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Pairable", NULL, "b", 1);
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StartDiscovery", NULL, NULL, "");
    P.scan_ticks = 0;
    P.scan_timer = timer_after(2000, bt_scan_tick, NULL);
    pane_rebuild();
  } else if (r->id >= 100) {
    if (part == 1 && r->trash) {
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "RemoveDevice", bt_done, "Forgotten", "o", r->data);
      pane_say("Forgetting...");
    } else if (r->val == 2) {
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", r->data, "org.bluez.Device1", "Disconnect", bt_done, "Disconnected", "");
      pane_say("Disconnecting...");
    } else if (r->val == 1) {
      snprintf(bt_path, sizeof bt_path, "%s", r->data);
      snprintf(bt_name, sizeof bt_name, "%s", r->text);
      bt_tries = 0;
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", r->data, "org.bluez.Device1", "Connect", bt_connected, bt_path, "");
      pane_say("Connecting...");
    } else {
      /* la busqueda estorba al emparejar; y sin "Pairable" BlueZ no guarda las llaves y luego no reconecta */
      if (P.scan_timer) { sd_event_source_disable_unref(P.scan_timer); P.scan_timer = NULL; }
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StopDiscovery", NULL, NULL, "");
      sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Pairable", NULL, "b", 1);
      snprintf(bt_path, sizeof bt_path, "%s", r->data);
      snprintf(bt_name, sizeof bt_name, "%s", r->text);
      /* de confianza ANTES de emparejar: al terminar, el audifono abre el audio por su cuenta y BlueZ lo deja
       * pasar sin preguntar (en KDE es la notificacion "Trust this device"; si nadie contesta, el audio se traba) */
      sd_bus_set_property(G.sys, "org.bluez", r->data, "org.bluez.Device1", "Trusted", NULL, "b", 1);
      sd_bus_message *pm = NULL; /* emparejar puede tardar: hasta 40 s */
      if (sd_bus_message_new_method_call(G.sys, &pm, "org.bluez", r->data, "org.bluez.Device1", "Pair") >= 0) {
        sd_bus_call_async(G.sys, NULL, pm, bt_paired, NULL, 40000000);
        sd_bus_message_unref(pm);
      }
      pane_say("Pairing...");
    }
  }
}
