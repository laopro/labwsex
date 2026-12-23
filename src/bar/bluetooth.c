/* bar/bluetooth.c: icono de Bluetooth: encendido o apagado (BlueZ), y restaurarlo al iniciar sesion */
#include "bar/bar.h"

/* Bluetooth encendido o apagado (BlueZ): se pregunta al iniciar y luego solo se escuchan sus cambios */
int bt_on = -1; /* -1: sin adaptador / sin BlueZ */
static char bt_path[96];
static void bt_set(int on) {
  if (on == bt_on) return;
  bt_on = on;
  bar_dirty_all();
  if (session_ready && on >= 0) session_put("bluetooth", on ? "on" : "off");
}
/* encender: primero se quita el bloqueo de rfkill y, cuando termina, se enciende el adaptador */
typedef struct { sd_bus_message_handler_t done; char adapter[]; } PowerOn;
static void bt_unblocked(int status, void *u) {
  PowerOn *p = u;
  bus_set("org.bluez", p->adapter, "org.bluez.Adapter1", "Powered", p->done, "b", 1);
  free(p);
}
void bt_power(const char *adapter, bool on, sd_bus_message_handler_t done) {
  if (!on) { bus_set("org.bluez", adapter, "org.bluez.Adapter1", "Powered", done, "b", 0); return; }
  const char *v[] = {"rfkill", "unblock", "bluetooth", NULL};
  PowerOn *p = malloc(sizeof *p + strlen(adapter) + 1);
  p->done = done;
  strcpy(p->adapter, adapter);
  pid_t pid = spawn(v, -1);
  if (pid > 0) wait_child(pid, bt_unblocked, p);
  else bt_unblocked(0, p); /* sin rfkill */
}
static bool bt_restored;
void bt_restore(void) {
  if (bt_restored || bt_on < 0 || !bt_path[0]) return;
  char v[16];
  if (!session_get("bluetooth", v, sizeof v)) {
    session_put("bluetooth", bt_on ? "on" : "off");
  } else {
    int want = !strcmp(v, "on");
    if (bt_on != want) bt_power(bt_path, want, NULL);
  }
  bt_restored = true;
}
static int bt_props(sd_bus_message *m) { /* a{sv} -> Powered, o -1 si no viene */
  int on = -1;
  if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return -1;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k;
    sd_bus_message_read(m, "s", &k);
    int b;
    if (!strcmp(k, "Powered") && sd_bus_message_read(m, "v", "b", &b) >= 0) on = !!b;
    else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  return on;
}
int bt_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, "org.bluez.Adapter1")) return 0;
  int on = bt_props(m);
  if (on >= 0) bt_set(on);
  return 0;
}
static int bt_got(sd_bus_message *m, void *u, sd_bus_error *e) {
  int on = -1;
  if (sd_bus_message_is_method_error(m, NULL) || sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") < 0) { bt_set(-1); return 0; }
  while (on < 0 && sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
    const char *op = NULL;
    sd_bus_message_read(m, "o", &op);
    sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
      const char *ifc;
      sd_bus_message_read(m, "s", &ifc);
      if (!strcmp(ifc, "org.bluez.Adapter1")) { on = bt_props(m); if (op) snprintf(bt_path, sizeof bt_path, "%s", op); }
      else sd_bus_message_skip(m, "a{sv}");
      sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
  }
  bt_set(on < 0 ? -1 : on);
  bt_restore();
  return 0;
}
void bt_query(void) { if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", bt_got, NULL, ""); }
int bt_owner(sd_bus_message *m, void *u, sd_bus_error *e) { bt_query(); return 0; } /* BlueZ arranco o se fue */
