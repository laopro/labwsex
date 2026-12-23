/* Test stand-in for logind on a private bus. Reads "sleep" and "wake" lines on stdin and sends PrepareForSleep.
 * Prints "held" when a program asks to delay sleep, and "released" when it lets the computer sleep. */
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

static int hold = -1;
static int inhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *what, *who, *why, *mode;
  int p[2];
  if (sd_bus_message_read(m, "ssss", &what, &who, &why, &mode) < 0 || pipe(p)) return -1;
  int r = sd_bus_reply_method_return(m, "h", p[1]);
  close(p[1]);
  if (strcmp(what, "sleep")) return r; /* the power button: nothing to watch */
  if (hold >= 0) close(hold);
  hold = p[0];
  puts("held");
  return r;
}
static const sd_bus_vtable API[] = {
    SD_BUS_VTABLE_START(0), SD_BUS_METHOD("Inhibit", "ssss", "h", inhibit, SD_BUS_VTABLE_UNPRIVILEGED), SD_BUS_VTABLE_END};

int main(void) {
  sd_bus *b;
  char line[16];
  setvbuf(stdout, NULL, _IOLBF, 0);
  setvbuf(stdin, NULL, _IONBF, 0);
  if (sd_bus_open_system(&b) < 0) return 1;
  if (sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/login1", "org.freedesktop.login1.Manager", API, NULL) < 0) return 2;
  if (sd_bus_request_name(b, "org.freedesktop.login1", 0) < 0) return 3;
  puts("ready");
  for (;;) {
    while (sd_bus_process(b, NULL) > 0) {}
    sd_bus_flush(b);
    struct pollfd f[] = {{sd_bus_get_fd(b), POLLIN, 0}, {0, POLLIN, 0}, {hold, POLLIN, 0}};
    if (poll(f, 3, -1) < 0) return 4;
    if (f[2].revents) { close(hold); hold = -1; puts("released"); }
    if (!f[1].revents) continue;
    if (!fgets(line, sizeof line, stdin)) return 0;
    sd_bus_emit_signal(b, "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "PrepareForSleep", "b", !strncmp(line, "sleep", 5));
  }
}
