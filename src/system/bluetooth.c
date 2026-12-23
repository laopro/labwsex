/* system/bluetooth.c: dispositivos emparejados: confianza y audio funcionando, y el agente que acepta emparejar */
#include "shell.h"

/* Bluetooth como en Windows, sin importar como se emparejo (panel, el propio audifono, otro programa):
 * todo dispositivo emparejado queda "de confianza" (se reconecta solo) y, si es de audio, se asegura
 * que el audio de verdad quede conectado y pase a ser la salida. Solo reacciona a avisos de BlueZ. */
/* OJO: aqui nada espera a BlueZ (todo asincrono). Mientras empareja, BlueZ le pregunta cosas a nuestro agente;
 * si la barra estuviera esperando una respuesta de BlueZ no le contestaria y el audio se quedaria trabado. */
static struct { char path[128], name[96]; int tries; bool busy; } bta;
static void bt_done_all(void) { bta.path[0] = 0; bta.busy = false; }
static void bt_finish(const char *say) {
  notify_local("bluetooth", bta.name[0] ? bta.name : "Bluetooth", say);
  bt_done_all();
}
static int bt_ensure_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  bta.busy = false;
  if (bta.path[0]) bt_ensure(bta.path);
  return 0;
}
static int bt_reconnect(sd_event_source *s, uint64_t t, void *u);
static int bt_conn_reply(sd_bus_message *m, void *u, sd_bus_error *e) {
  /* el primer intento tras desconectar suele fallar al instante: se reintenta; si no, se vuelve a mirar */
  if (sd_bus_message_is_method_error(m, NULL) && ++bta.tries <= 8) { timer_after(4000, bt_reconnect, NULL); return 0; }
  timer_after(3000, bt_ensure_later, NULL);
  return 0;
}
static int bt_reconnect(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  bluez(bta.path, "Device1", "Connect", bt_conn_reply, NULL, "");
  return 0;
}
static int bt_disc_reply(sd_bus_message *m, void *u, sd_bus_error *e) {
  timer_after(3000, bt_reconnect, NULL);
  return 0;
}
static void bt_audio_ready(const char *out, int st, void *u) {
  bar_refresh_volume();
  if (out && !strncmp(out, "ok", 2)) { /* el audio ya sale por ahi */
    bt_finish("Connected and ready to use");
    return;
  }
  if (++bta.tries > 8) {
    bt_finish("Couldn't connect the audio. Put it back in its case, take it out and try again");
    return;
  }
  /* conectado "a medias" (sin audio): asi se quedan muchos audifonos al emparejar (p. ej. Redmi Buds) y
   * "Connect" solo responde "busy". Lo que si funciona es desconectar y volver a conectar. */
  bluez(bta.path, "Device1", "Disconnect", bt_disc_reply, NULL, "");
}
/* respuesta de GetAll(Device1): decide que hacer */
static int bt_got(sd_bus_message *m, void *u, sd_bus_error *e) {
  int paired = 0, conn = 0, trusted = 0;
  bool audio = false;
  if (sd_bus_message_is_method_error(m, NULL)) { bt_done_all(); return 0; }
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    if (!strcmp(k, "Paired") || !strcmp(k, "Bonded")) paired |= bus_int(m, "b", 0);
    else if (!strcmp(k, "Connected")) conn = bus_int(m, "b", 0);
    else if (!strcmp(k, "Trusted")) trusted = bus_int(m, "b", 0);
    else if (!strcmp(k, "Alias")) bus_copy(m, bta.name, sizeof bta.name);
    else if (!strcmp(k, "Icon")) {
      char icon[32] = "";
      bus_copy(m, icon, sizeof icon);
      audio |= !strncmp(icon, "audio-", 6);
    } else if (!strcmp(k, "UUIDs") && sd_bus_message_enter_container(m, 'v', "as") > 0) {
      sd_bus_message_enter_container(m, 'a', "s");
      const char *id;
      while (sd_bus_message_read(m, "s", &id) > 0)
        if (!strncmp(id, "0000110b", 8) || !strncmp(id, "0000111e", 8) || !strncmp(id, "00001108", 8)) audio = true; /* audio, manos libres, auricular */
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    }
  }
  if (!conn) { bt_done_all(); return 0; }
  if (!paired) { /* se conecto antes de terminar de emparejar: volver a mirar en un rato */
    if (++bta.tries <= 10) timer_after(2000, bt_ensure_later, NULL); else bt_done_all();
    return 0;
  }
  if (!trusted) /* "de confianza": se reconecta solo la proxima vez, como en Windows */
    bluez_set(bta.path, "Device1", "Trusted", true, NULL);
  const char *dev = strstr(bta.path, "/dev_");
  if (!audio || !dev || strlen(dev + 5) >= 24) { bt_done_all(); return 0; }
  bt_audio_use(dev + 5, bt_audio_ready);
  return 0;
}
void bt_ensure(const char *path) {
  if (bta.busy) return; /* ya se esta encargando (de uno a la vez) */
  if (!path || path == bta.path || !*path) path = bta.path; /* bt_ensure_later pasa bta.path: no copiarlo sobre si mismo */
  else {
    if (strcmp(bta.path, path)) { bta.tries = 0; bta.name[0] = 0; }
    snprintf(bta.path, sizeof bta.path, "%s", path);
  }
  if (!bta.path[0]) return;
  bta.busy = true;
  if (sd_bus_call_method_async(G.sys, NULL, "org.bluez", bta.path, "org.freedesktop.DBus.Properties", "GetAll", bt_got, NULL, "s", "org.bluez.Device1") < 0)
    bt_done_all(); /* nunca quedarse "ocupado" sin nada en marcha */
}
static int bt_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *iface = NULL, *path = sd_bus_message_get_path(m);
  if (!path || !strstr(path, "/dev_") || sd_bus_message_read(m, "s", &iface) < 0 || strcmp(iface, "org.bluez.Device1")) return 0;
  bool act = false;
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    if (!strcmp(k, "UUIDs")) act = true; /* servicios recien leidos */
    else if (!strcmp(k, "Connected") || !strcmp(k, "Paired") || !strcmp(k, "Bonded") || !strcmp(k, "ServicesResolved")) act |= bus_int(m, "b", 0);
  }
  if (act) bt_ensure(path);
  return 0;
}
/* Agente de Bluetooth: sin uno, BlueZ no puede emparejar casi nada (audifonos, mandos...). Como en Windows,
 * lo pide el usuario desde el panel, asi que se acepta solo (sin PIN que escribir). */
static int ag_ok(sd_bus_message *m, void *u, sd_bus_error *e) { return sd_bus_reply_method_return(m, ""); }
static int ag_pin(sd_bus_message *m, void *u, sd_bus_error *e) { return sd_bus_reply_method_return(m, "s", "0000"); }
static int ag_passkey(sd_bus_message *m, void *u, sd_bus_error *e) { return sd_bus_reply_method_return(m, "u", 0); }
static const sd_bus_vtable AGENT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPinCode", "o", "s", ag_pin, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPinCode", "os", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPasskey", "o", "u", ag_passkey, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPasskey", "ouq", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestConfirmation", "ou", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestAuthorization", "o", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AuthorizeService", "os", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Cancel", "", "", ag_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static int ag_registered(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (!sd_bus_message_is_method_error(m, NULL))
    bluez("/org/bluez", "AgentManager1", "RequestDefaultAgent", NULL, NULL, "o", "/labwc/agent");
  return 0;
}
static void bt_agent(void) {
  sd_bus_add_object_vtable(G.sys, NULL, "/labwc/agent", "org.bluez.Agent1", AGENT, NULL);
  bluez("/org/bluez", "AgentManager1", "RegisterAgent", ag_registered, NULL, "os", "/labwc/agent",
                           "NoInputNoOutput");
}
/* si BlueZ se reinicia (o arranca despues que la barra) hay que volver a registrarse */
static int bluez_owner(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *name, *old, *now;
  if (sd_bus_message_read(m, "sss", &name, &old, &now) >= 0 && now && *now) bt_agent();
  return 0;
}
void bluetooth_init(void) {
  if (!G.sys) return;
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',"
      "member='PropertiesChanged',arg0='org.bluez.Device1'",
                   bt_changed, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", bluez_owner, NULL);
  bt_agent();
}
