/* Test stand-in for logind, UPower and power-profiles-daemon on a private bus. Prints what it is asked to do.
 * On stdin: "lid 1", "lid 0", and "hold REASON" (an app asks to keep the computer awake). */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

static int lid;
static unsigned held;
static char mode[32] = "balanced", base[32];
static int inhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *what, *who, *why, *how;
  int p[2];
  if (sd_bus_message_read(m, "ssss", &what, &who, &why, &how) < 0 || pipe(p)) return -1;
  printf("inhibit %s\n", what);
  return sd_bus_reply_method_return(m, "h", p[1]); /* both ends stay open here */
}
static int can(sd_bus_message *m, void *u, sd_bus_error *e) {
  return sd_bus_reply_method_return(m, "s", strstr(sd_bus_message_get_member(m), "Then") ? "no" : "yes");
}
static int act(sd_bus_message *m, void *u, sd_bus_error *e) {
  printf("do %s\n", sd_bus_message_get_member(m));
  return sd_bus_reply_method_return(m, "");
}
static int bright(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *k, *dev;
  uint32_t v;
  char p[256];
  if (sd_bus_message_read(m, "ssu", &k, &dev, &v) < 0) return -1;
  snprintf(p, sizeof p, "/sys/class/%s/%s/brightness", k, dev);
  FILE *f = fopen(p, "w");
  if (f) { fprintf(f, "%u\n", v); fclose(f); }
  printf("brightness %u\n", v);
  return sd_bus_reply_method_return(m, "");
}
static int hold(sd_bus_message *m, void *u, sd_bus_error *e) {
  strcpy(base, mode);
  strcpy(mode, "power-saver");
  puts("saver on");
  return sd_bus_reply_method_return(m, "u", ++held);
}
static int release(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (*base) strcpy(mode, base);
  *base = 0;
  puts("saver off");
  return sd_bus_reply_method_return(m, "");
}
static int get_mode(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *r, void *u, sd_bus_error *e) { return sd_bus_message_append(r, "s", mode); }
static int set_mode(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *v, void *u, sd_bus_error *e) {
  const char *s;
  if (sd_bus_message_read(v, "s", &s) < 0) return -1;
  snprintf(mode, sizeof mode, "%s", s);
  *base = 0;
  printf("mode %s\n", s);
  return 0;
}
static int get_lid(sd_bus *b, const char *p, const char *i, const char *n, sd_bus_message *r, void *u, sd_bus_error *e) { return sd_bus_message_append(r, "b", lid); }
#define M(name, in, out, fn) SD_BUS_METHOD(name, in, out, fn, SD_BUS_VTABLE_UNPRIVILEGED)
static const sd_bus_vtable MANAGER[] = {SD_BUS_VTABLE_START(0), M("Inhibit", "ssss", "h", inhibit), M("CanHibernate", "", "s", can),
  M("CanSuspendThenHibernate", "", "s", can), M("Suspend", "b", "", act), M("Hibernate", "b", "", act), M("PowerOff", "b", "", act), SD_BUS_VTABLE_END};
static const sd_bus_vtable SESSION[] = {SD_BUS_VTABLE_START(0), M("SetBrightness", "ssu", "", bright), SD_BUS_VTABLE_END};
static const sd_bus_vtable UPOWER[] = {SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("LidIsClosed", "b", get_lid, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE), SD_BUS_VTABLE_END};
static const sd_bus_vtable PROFILES[] = {SD_BUS_VTABLE_START(0), M("HoldProfile", "sss", "u", hold), M("ReleaseProfile", "u", "", release),
  SD_BUS_WRITABLE_PROPERTY("ActiveProfile", "s", get_mode, set_mode, 0, SD_BUS_VTABLE_UNPRIVILEGED), SD_BUS_VTABLE_END};

int main(void) {
  sd_bus *b, *user;
  char line[64];
  setvbuf(stdout, NULL, _IOLBF, 0);
  setvbuf(stdin, NULL, _IONBF, 0);
  if (sd_bus_open_system(&b) < 0 || sd_bus_open_user(&user) < 0) return 1;
  sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/login1", "org.freedesktop.login1.Manager", MANAGER, NULL);
  sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session", SESSION, NULL);
  sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/UPower", "org.freedesktop.UPower", UPOWER, NULL);
  sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles", PROFILES, NULL);
  if (sd_bus_request_name(b, "org.freedesktop.login1", 0) < 0 || sd_bus_request_name(b, "org.freedesktop.UPower", 0) < 0 ||
      sd_bus_request_name(b, "org.freedesktop.UPower.PowerProfiles", 0) < 0) return 2;
  puts("ready");
  for (;;) {
    while (sd_bus_process(b, NULL) > 0) {}
    sd_bus_flush(b);
    struct pollfd f[] = {{sd_bus_get_fd(b), POLLIN, 0}, {0, POLLIN, 0}};
    if (poll(f, 2, -1) < 0) return 3;
    if (!f[1].revents) continue;
    if (!fgets(line, sizeof line, stdin)) return 0;
    line[strcspn(line, "\n")] = 0;
    if (!strncmp(line, "lid ", 4)) {
      lid = atoi(line + 4);
      sd_bus_emit_properties_changed(b, "/org/freedesktop/UPower", "org.freedesktop.UPower", "LidIsClosed", NULL);
    } else if (!strncmp(line, "hold ", 5)) {
      int r = sd_bus_call_method(user, "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "Inhibit", NULL,
                                 NULL, "ss", "test", line + 5);
      puts(r < 0 ? "hold failed" : "holding");
    }
  }
}
