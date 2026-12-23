/* core/bus.c: leer valores de D-Bus */
#include "core/core.h"

char *bus_str(sd_bus_message *m, const char *sig) { /* variante de texto ("s" u "o"): copia, o NULL */
  const char *s = NULL;
  char *r = NULL;
  if (sd_bus_message_enter_container(m, 'v', sig) > 0) {
    if (sd_bus_message_read_basic(m, sig[0], &s) > 0 && s) r = strdup(s);
    sd_bus_message_exit_container(m);
  }
  return r;
}
int bus_int(sd_bus_message *m, const char *sig) { /* variante "b", "i" o "u" */
  int v = 0;
  sd_bus_message_read(m, "v", sig, &v);
  return v;
}
