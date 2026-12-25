/* Test stand-in for NetworkManager on a private bus: it only says that Wi-Fi is on */
#include <stdio.h>
#include <systemd/sd-bus.h>

static int on = 1;
static const sd_bus_vtable API[] = {SD_BUS_VTABLE_START(0), SD_BUS_PROPERTY("WirelessEnabled", "b", NULL, 0, 0), SD_BUS_VTABLE_END};
int main(void) {
  sd_bus *b;
  if (sd_bus_open_system(&b) < 0) return 1;
  if (sd_bus_add_object_vtable(b, NULL, "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager", API, &on) < 0) return 2;
  if (sd_bus_request_name(b, "org.freedesktop.NetworkManager", 0) < 0) return 3;
  puts("ready"); fflush(stdout);
  for (;;) if (sd_bus_process(b, NULL) == 0) sd_bus_wait(b, UINT64_MAX);
}
