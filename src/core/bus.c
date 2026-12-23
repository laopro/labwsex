/* core/bus.c: leer valores y diccionarios de D-Bus */
#include "core/core.h"

/* Recorre un diccionario ("sv", "sa{sv}"...): deja en k la clave y el mensaje listo para leer su valor. Lo que no se lea
 * (o venga con otro tipo) se salta solo. Empieza con k en NULL y hay que llegar al final: sin break */
bool bus_next(sd_bus_message *m, const char *pair, const char **k) {
  if (*k) {
    if (sd_bus_message_at_end(m, false) == 0) sd_bus_message_skip(m, pair + 1);
    sd_bus_message_exit_container(m);
  } else {
    char all[32];
    snprintf(all, sizeof all, "{%s}", pair);
    if (sd_bus_message_enter_container(m, 'a', all) <= 0) return false;
  }
  if (sd_bus_message_enter_container(m, 'e', pair) > 0 && sd_bus_message_read_basic(m, pair[0], k) > 0) return true;
  *k = NULL;
  sd_bus_message_exit_container(m);
  return false;
}
char *bus_str(sd_bus_message *m) { /* variante de texto o de ruta: copia, o NULL si es otra cosa */
  const char *s = NULL;
  if (sd_bus_message_read(m, "v", "s", &s) <= 0) sd_bus_message_read(m, "v", "o", &s);
  return s ? strdup(s) : NULL;
}
void bus_copy(sd_bus_message *m, char *out, size_t n) {
  const char *s;
  if (sd_bus_message_read(m, "v", "s", &s) > 0) snprintf(out, n, "%s", s);
}
int bus_int(sd_bus_message *m, const char *sig, int def) { /* variante "b", "i", "u" o "y"; def si es de otro tipo */
  union { int i; uint8_t y; } v;
  return sd_bus_message_read(m, "v", sig, &v) > 0 ? (*sig == 'y' ? v.y : v.i) : def;
}
