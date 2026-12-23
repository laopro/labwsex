/* bar/session_state.c: recordar Wi-Fi, Bluetooth e idioma entre sesiones (~/.config/labwc/state) */
#include "bar/bar.h"

bool session_ready; /* ya se restauro lo de la sesion anterior: desde aqui se guardan los cambios */
bool session_get(const char *k, char *out, size_t n) {
  char *p = path_join(G.cfg, "state"), *s = read_file(p, NULL);
  free(p);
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
  char *p = path_join(G.cfg, "state"), *s = read_file(p, NULL), *tmp = path_join(G.cfg, ".state.tmp");
  FILE *f = fopen(tmp, "we");
  if (f) {
    size_t kl = strlen(k);
    for (char *l = s, *e; l && *l; l = e) {
      e = l + strcspn(l, "\n");
      if (!(!strncmp(l, k, kl) && l[kl] == '=') && e > l) fprintf(f, "%.*s\n", (int)(e - l), l);
      if (*e) e++;
    }
    fprintf(f, "%s=%s\n", k, v);
    fclose(f);
    rename(tmp, p);
  }
  free(s); free(p); free(tmp);
}
int wifi_changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc;
  if (sd_bus_message_read(m, "s", &ifc) < 0 || strcmp(ifc, NMS) || sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return 0;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k;
    int b;
    if (sd_bus_message_read(m, "s", &k) >= 0 && !strcmp(k, "WirelessEnabled") && sd_bus_message_read(m, "v", "b", &b) >= 0) {
      if (session_ready) session_put("wifi", b ? "on" : "off");
    } else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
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
  bt_restore();
  refresh_layout();
  if (!session_get("keyboard", v, sizeof v)) { if (layout_text[0]) session_put("keyboard", layout_text); }
  else {
    layouts_load();
    for (int i = 1; i < nlayouts; i++) if (!strcmp(layouts[i], v) && strcmp(layout_text, v)) { layout_pick(i); break; }
  }
  session_ready = true;
  return 0;
}
