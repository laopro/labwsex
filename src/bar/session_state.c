/* bar/session_state.c: recordar Wi-Fi, Bluetooth e idioma entre sesiones (~/.config/labwc/state) */
#include "bar/bar.h"

bool session_ready; /* ya se restauro lo de la sesion anterior y no se esta apagando: los cambios se guardan */
bool session_get(const char *k, char *out, size_t n) {
  char *s = read_in(G.cfg, "state");
  bool ok = false;
  size_t kl = strlen(k);
  for (char *l = s, *e; l && *l && !ok; l = e) {
    e = l + strcspn(l, "\n");
    if (!strncmp(l, k, kl) && l[kl] == '=') { snprintf(out, n, "%.*s", (int)(e - l - kl - 1), l + kl + 1); ok = true; }
    if (*e) e++;
  }
  free(s);
  return ok;
}
void session_put(const char *k, const char *v) {
  char cur[32];
  if (session_get(k, cur, sizeof cur) && !strcmp(cur, v)) return;
  char *p = path_join(G.cfg, "state"), *s = read_file(p, NULL), *rest = s, *l;
  FILE *f = save_begin(p);
  size_t kl = strlen(k);
  while (f && (l = strsep(&rest, "\n")))
    if (*l && !(!strncmp(l, k, kl) && l[kl] == '=')) fprintf(f, "%s\n", l);
  if (f) fprintf(f, "%s=%s\n", k, v);
  save_end(f, p, true);
  free(s); free(p);
}
int wifi_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, NMS)) return 0;
  int on = -1;
  for (const char *k = NULL; bus_next(m, "sv", &k);) if (!strcmp(k, "WirelessEnabled")) on = bus_int(m, "b", -1);
  if (on >= 0 && session_ready) session_put("wifi", on ? "on" : "off");
  return 0;
}
int session_ending(sd_bus_message *m, void *u, sd_bus_error *e) { /* al apagar, los servicios se van apagando solos: eso no se guarda */
  int start = 0;
  sd_bus_message_read(m, "b", &start);
  session_ready = !start;
  return 0;
}
int session_restore(sd_event_source *src, uint64_t t, void *u) {
  sd_event_source_unref(src);
  char v[16];
  int won = -1;
  if (G.sys && sd_bus_get_property_trivial(G.sys, NMS, "/org/freedesktop/NetworkManager", NMS, "WirelessEnabled", NULL, 'b', &won) < 0) won = -1;
  if (won >= 0 && !session_get("wifi", v, sizeof v)) session_put("wifi", won ? "on" : "off"); /* la primera vez: como esta ahora */
  else if (won >= 0) {
    int want = !strcmp(v, "on");
    if (won != want)
      sd_bus_call_method_async(G.sys, NULL, NMS, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "Set", NULL, NULL,
                               "ssv", NMS, "WirelessEnabled", "b", want);
  }
  refresh_layout();
  if (!session_get("keyboard", v, sizeof v)) { if (layout_text[0]) session_put("keyboard", layout_text); }
  else {
    layouts_load();
    for (int i = 1; i < nlayouts; i++) if (!strcmp(layout_code(i), v) && strcmp(layout_text, v)) { layout_pick(i); break; }
  }
  session_ready = true;
  return 0;
}
