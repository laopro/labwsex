/* bar/bluetooth.c: icono de Bluetooth: encendido o apagado (BlueZ), y dejarlo como estaba al entrar y al volver de hibernar */
#include "bar/bar.h"

/* Bluetooth encendido o apagado (BlueZ): se pregunta al iniciar y luego solo se escuchan sus cambios */
int bt_on = -1; /* -1: sin adaptador / sin BlueZ */
static char bt_path[96];
/* El adaptador aparece al arrancar y al volver de hibernar, y BlueZ siempre lo enciende (AutoEnable). Hasta esta hora manda lo
 * guardado; despues se guarda tambien lo que cambie otro programa. Lo que se pide en el panel o en Settings vale siempre (bt_decided). */
static uint64_t bt_settled;
void bt_decided(const char *state) { if (!strcmp(state, "on") || !strcmp(state, "off")) session_put("bluetooth", state); }
static void bt_set(int on) {
  char v[16];
  if (on >= 0 && now_ms() < bt_settled) {
    if (session_get("bluetooth", v, sizeof v) && on != !strcmp(v, "on")) bt_power(bt_path, !on, NULL);
  } else if (on >= 0 && on != bt_on && session_ready) session_put("bluetooth", on ? "on" : "off");
  if (on == bt_on) return;
  bt_on = on;
  bar_dirty_all();
}
/* encender: primero se quita el bloqueo de rfkill y, cuando termina, se enciende el adaptador */
typedef struct { sd_bus_message_handler_t done; char adapter[]; } PowerOn;
static void bt_unblocked(int status, void *u) {
  PowerOn *p = u;
  bluez_set(p->adapter, "Adapter1", "Powered", true, p->done);
  free(p);
}
void bt_power(const char *adapter, bool on, sd_bus_message_handler_t done) {
  bt_decided(on ? "on" : "off");
  if (!on) { bluez_set(adapter, "Adapter1", "Powered", false, done); return; }
  const char *v[] = {"rfkill", "unblock", "bluetooth", NULL};
  PowerOn *p = malloc(sizeof *p + strlen(adapter) + 1);
  p->done = done;
  strcpy(p->adapter, adapter);
  pid_t pid = spawn(v, -1);
  if (pid > 0) wait_child(pid, bt_unblocked, p);
  else bt_unblocked(0, p); /* sin rfkill */
}
static int bt_props(sd_bus_message *m) { /* a{sv} -> Powered, o -1 si no viene */
  int on = -1;
  for (const char *k = NULL; bus_next(m, "sv", &k);) if (!strcmp(k, "Powered")) on = bus_int(m, "b", -1);
  return on;
}
static int bt_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, "org.bluez.Adapter1")) return 0;
  int on = bt_props(m);
  if (on >= 0) bt_set(on);
  return 0;
}
static int bt_got(sd_bus_message *m, void *u, sd_bus_error *e) { /* el primer adaptador */
  int on = -1;
  if (!sd_bus_message_is_method_error(m, NULL))
    for (const char *path = NULL; bus_next(m, "oa{sa{sv}}", &path);)
      for (const char *ifc = NULL; bus_next(m, "sa{sv}", &ifc);)
        if (on < 0 && !strcmp(ifc, "org.bluez.Adapter1")) { on = bt_props(m); snprintf(bt_path, sizeof bt_path, "%s", path); }
  bt_set(on);
  return 0;
}
static void bt_query(void) {
  bt_settled = now_ms() + 5000;
  if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", bt_got, NULL, "");
}
static int bt_owner(sd_bus_message *m, void *u, sd_bus_error *e) { bt_query(); return 0; } /* BlueZ arranco o se fue */
static int bt_object(sd_bus_message *m, void *u, sd_bus_error *e) { /* adaptador conectado o quitado; los dispositivos cuelgan de el y no importan */
  const char *path;
  if (sd_bus_message_read(m, "o", &path) >= 0 && !strncmp(path, "/org/bluez/", 11) && !strchr(path + 11, '/')) bt_query();
  return 0;
}
void bt_watch(void) {
  if (!G.sys) return;
  sd_bus_match_signal(G.sys, NULL, "org.bluez", NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", bt_changed, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", bt_owner, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", bt_object, NULL);
  bt_query();
}
