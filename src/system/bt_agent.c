/* system/bt_agent.c: el agente de Bluetooth: contesta a BlueZ al emparejar y muestra los codigos */
#include "shell.h"

/* Solo se acepta lo que tu pediste desde el panel. Que un aparato de fuera intente emparejarse por su cuenta se rechaza */
#define NO(m) sd_bus_reply_method_errorf(m, "org.bluez.Error.Rejected", "Not requested here")
static const char *path_of(sd_bus_message *m) { const char *p = ""; sd_bus_message_read(m, "o", &p); return p; }
static int a_ok(sd_bus_message *m, void *u, sd_bus_error *e) { return sd_bus_reply_method_return(m, ""); }
static int a_no(sd_bus_message *m, void *u, sd_bus_error *e) { return NO(m); }
static int a_pair(sd_bus_message *m, void *u, sd_bus_error *e) { return bt_pairing(path_of(m)) ? a_ok(m, u, e) : NO(m); }
static int a_service(sd_bus_message *m, void *u, sd_bus_error *e) { return bt_known(path_of(m)) ? a_ok(m, u, e) : NO(m); }
static int a_pin(sd_bus_message *m, void *u, sd_bus_error *e) { /* aparatos viejos sin teclado: casi siempre 0000 */
  return bt_pairing(path_of(m)) ? sd_bus_reply_method_return(m, "s", "0000") : NO(m);
}
static void show(const char *path, const char *fmt, const char *code) {
  char t[96];
  snprintf(t, sizeof t, fmt, code);
  bt_code(path, t);
}
static int a_show_pin(sd_bus_message *m, void *u, sd_bus_error *e) { /* teclados: el codigo se escribe en ellos */
  const char *p = path_of(m), *pin = "";
  sd_bus_message_read(m, "s", &pin);
  show(p, "Type %s on it and press Enter", pin);
  return a_ok(m, u, e);
}
static int a_show_key(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *p = path_of(m);
  uint32_t key = 0;
  uint16_t typed = 0; /* avisa con cada tecla: basta la primera vez */
  char s[16];
  sd_bus_message_read(m, "uq", &key, &typed);
  snprintf(s, sizeof s, "%06u", key);
  if (!typed) show(p, "Type %s on it and press Enter", s);
  return a_ok(m, u, e);
}
static int a_confirm(sd_bus_message *m, void *u, sd_bus_error *e) { /* telefonos: el mismo codigo en los dos lados; en unos audifonos no hay nada que aceptar */
  const char *p = path_of(m);
  uint32_t key = 0;
  char s[16];
  if (!bt_pairing(p)) return NO(m);
  sd_bus_message_read(m, "u", &key);
  snprintf(s, sizeof s, "%06u", key);
  if (!bt_no_screen(p)) show(p, "If it asks, accept there. The code is %s", s);
  return a_ok(m, u, e);
}
static const sd_bus_vtable AGENT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", a_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPinCode", "o", "s", a_pin, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPinCode", "os", "", a_show_pin, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestPasskey", "o", "u", a_no, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DisplayPasskey", "ouq", "", a_show_key, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestConfirmation", "ou", "", a_confirm, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RequestAuthorization", "o", "", a_pair, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AuthorizeService", "os", "", a_service, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Cancel", "", "", a_ok, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
static int registered(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (!sd_bus_message_is_method_error(m, NULL)) bluez("/org/bluez", "AgentManager1", "RequestDefaultAgent", NULL, NULL, "o", "/labwc/agent");
  return 0;
}
void bt_agent(void) { bluez("/org/bluez", "AgentManager1", "RegisterAgent", registered, NULL, "os", "/labwc/agent", "DisplayYesNo"); }
void bt_agent_init(void) { sd_bus_add_object_vtable(G.sys, NULL, "/labwc/agent", "org.bluez.Agent1", AGENT, NULL); }
