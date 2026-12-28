/* tray.c: an app with a tray icon of one color and a menu, for tray.py. usage: tray ID RRGGBB; prints what it is asked to do */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>

static const char *id;
static uint32_t color;
static int text(sd_bus *b, const char *p, const char *i, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  return sd_bus_message_append(r, "s", !strcmp(prop, "Id") || !strcmp(prop, "Title") ? id : !strcmp(prop, "Status") ? "Active" : "");
}
static int menu(sd_bus *b, const char *p, const char *i, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  return sd_bus_message_append(r, "o", "/Menu");
}
static int pixmap(sd_bus *b, const char *p, const char *i, const char *prop, sd_bus_message *r, void *u, sd_bus_error *e) {
  uint32_t px[32 * 32];
  for (int k = 0; k < 32 * 32; k++) px[k] = __builtin_bswap32(0xff000000 | color);
  sd_bus_message_open_container(r, 'a', "(iiay)");
  sd_bus_message_open_container(r, 'r', "iiay");
  sd_bus_message_append(r, "ii", 32, 32);
  sd_bus_message_append_array(r, 'y', px, sizeof px);
  sd_bus_message_close_container(r);
  return sd_bus_message_close_container(r);
}
static int asked(sd_bus_message *m, void *u, sd_bus_error *e) {
  printf("%s\n", sd_bus_message_get_member(m)); fflush(stdout);
  return !strcmp(sd_bus_message_get_member(m), "AboutToShow") ? sd_bus_reply_method_return(m, "b", 0) : sd_bus_reply_method_return(m, "");
}
static int layout(sd_bus_message *m, void *u, sd_bus_error *e) {
  return sd_bus_reply_method_return(m, "u(ia{sv}av)", 1, 0, 0, 2, "(ia{sv}av)", 1, 1, "label", "s", "One", 0, "(ia{sv}av)", 2, 1, "label", "s", "Two", 0);
}
static const sd_bus_vtable ITEM[] = {SD_BUS_VTABLE_START(0), SD_BUS_PROPERTY("Id", "s", text, 0, 0), SD_BUS_PROPERTY("Title", "s", text, 0, 0),
    SD_BUS_PROPERTY("Status", "s", text, 0, 0), SD_BUS_PROPERTY("IconName", "s", text, 0, 0), SD_BUS_PROPERTY("IconPixmap", "a(iiay)", pixmap, 0, 0),
    SD_BUS_PROPERTY("Menu", "o", menu, 0, 0), SD_BUS_METHOD("Activate", "ii", "", asked, SD_BUS_VTABLE_UNPRIVILEGED), SD_BUS_VTABLE_END};
static const sd_bus_vtable MENU[] = {SD_BUS_VTABLE_START(0), SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)", layout, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AboutToShow", "i", "b", asked, SD_BUS_VTABLE_UNPRIVILEGED), SD_BUS_METHOD("Event", "isvu", "", asked, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};

int main(int argc, char **argv) {
  sd_bus *bus;
  id = argv[1]; color = strtoul(argv[2], NULL, 16);
  if (argc != 3 || sd_bus_open_user(&bus) < 0) return 1;
  sd_bus_add_object_vtable(bus, NULL, "/StatusNotifierItem", "org.kde.StatusNotifierItem", ITEM, NULL);
  sd_bus_add_object_vtable(bus, NULL, "/Menu", "com.canonical.dbusmenu", MENU, NULL);
  if (sd_bus_call_method(bus, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher",
                         "RegisterStatusNotifierItem", NULL, NULL, "s", "/StatusNotifierItem") < 0) return 1;
  for (;;) if (sd_bus_process(bus, NULL) == 0) sd_bus_wait(bus, UINT64_MAX);
}
