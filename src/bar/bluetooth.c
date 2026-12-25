/* bar/bluetooth.c: icono de Bluetooth: encendido o apagado (BlueZ), y cambiarlo */
#include "bar/bar.h"
#include "system/rfkill.h"

/* Bluetooth encendido o apagado (BlueZ): se pregunta al iniciar y luego solo se escuchan sus cambios */
int bt_on = -1; /* -1: sin adaptador / sin BlueZ */
static void bt_set(int on) {
  if (on == bt_on) return;
  bt_on = on;
  bar_dirty_all();
}
void bt_power(bool on, void (*done)(int status, void *data)) {
  const char *v[] = {"sh", "-c", on ? BT_ON : BT_OFF, NULL};
  wait_child(spawn(v, -1), done, NULL);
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
        if (on < 0 && !strcmp(ifc, "org.bluez.Adapter1")) on = bt_props(m);
  bt_set(on);
  return 0;
}
static void bt_query(void) {
  if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", bt_got, NULL, "");
}
static int bt_owner(sd_bus_message *m, void *u, sd_bus_error *e) { bt_query(); return 0; } /* BlueZ arranco o se fue */
void bt_watch(void) {
  if (!G.sys) return;
  sd_bus_match_signal(G.sys, NULL, "org.bluez", NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", bt_changed, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", bt_owner, NULL);
  /* adaptador conectado o quitado */
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", bt_owner, NULL);
  bt_query();
}
