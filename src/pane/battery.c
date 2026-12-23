/* pane/battery.c: panel de bateria: porcentaje, brillo y modo de energia */
#include "pane/pane.h"

#define PP "org.freedesktop.UPower.PowerProfiles"
#define PP_PATH "/org/freedesktop/UPower/PowerProfiles"
static const char *const PROF[][3] = {
    {"power-saver", "Best battery life", "Longer battery life"},
    {"balanced", "Balanced", "Everyday use"},
    {"performance", "Best performance", "Maximum power"},
};
static int prof_index(void) { /* -1 sin power-profiles-daemon */
  char *cur = NULL;
  int k = -1;
  if (sd_bus_get_property_string(G.sys, PP, PP_PATH, PP, "ActiveProfile", NULL, &cur) >= 0 && cur)
    for (int i = 0; i < 3; i++) if (!strcmp(cur, PROF[i][0])) k = i;
  free(cur);
  return k;
}
static void brightness_row(bool icon) {
  DIR *d;
  struct dirent *e;
  if (!P.bl[0]) {
    d = opendir("/sys/class/backlight");
    while (d && (e = readdir(d))) {
      if (e->d_name[0] == '.') continue;
      char dir[300];
      snprintf(dir, sizeof dir, "/sys/class/backlight/%s", e->d_name);
      char *m = line_of(dir, "max_brightness");
      if (m && atol(m) > 0) { snprintf(P.bl, sizeof P.bl, "%s", e->d_name); P.bl_max = atol(m); }
      free(m);
      if (P.bl[0]) break;
    }
    if (d) closedir(d);
  }
  if (!P.bl[0]) return;
  char dir[300];
  snprintf(dir, sizeof dir, "/sys/class/backlight/%s", P.bl);
  char *c = line_of(dir, "brightness");
  Row *r = row_add(R_SLIDER, 1, NULL, NULL);
  r->val = c ? (int)((atol(c) * 100 + P.bl_max / 2) / P.bl_max) : 50;
  if (icon) snprintf(r->icon, sizeof r->icon, "display-brightness-symbolic");
  free(c);
}
/* como Windows 10: porcentaje, tiempo que queda, modo de energia con paradas y brillo */
void battery_rows(void) {
  DIR *d = opendir("/sys/class/power_supply");
  struct dirent *e;
  bool found = false;
  while (d && (e = readdir(d))) {
    if (strncmp(e->d_name, "BAT", 3)) continue;
    char dir[300];
    snprintf(dir, sizeof dir, "/sys/class/power_supply/%s", e->d_name);
    char *cap = line_of(dir, "capacity"), *st = line_of(dir, "status");
    char t[96], sub[96] = "";
    snprintf(t, sizeof t, "%s%%", cap ? cap : "?");
    int64_t sec = 0;
    bool chg = st && !strcmp(st, "Charging");
    sd_bus_get_property_trivial(G.sys, "org.freedesktop.UPower", "/org/freedesktop/UPower/devices/DisplayDevice", "org.freedesktop.UPower.Device",
                                chg ? "TimeToFull" : "TimeToEmpty", NULL, 'x', &sec);
    int hh = (int)(sec / 3600), mm = (int)(sec % 3600 / 60);
    if (st && !strcmp(st, "Full")) snprintf(sub, sizeof sub, "Fully charged");
    else if (chg && sec > 0) { if (hh) snprintf(sub, sizeof sub, "Charging · %d h %d min until full", hh, mm); else snprintf(sub, sizeof sub, "Charging · %d min until full", mm); }
    else if (chg) snprintf(sub, sizeof sub, "Charging");
    else if (st && !strcmp(st, "Discharging") && sec > 0) { if (hh) snprintf(sub, sizeof sub, "%d h %d min remaining", hh, mm); else snprintf(sub, sizeof sub, "%d min remaining", mm); }
    else snprintf(sub, sizeof sub, "%s", st && !strcmp(st, "Discharging") ? "On battery" : "Plugged in");
    Row *r = row_add(R_TITLE, 0, t, NULL);
    snprintf(r->icon, sizeof r->icon, "%s", chg ? "battery-good-charging-symbolic" : "battery-good-symbolic");
    row_add(R_TEXT, 0, sub, NULL);
    free(cap); free(st);
    found = true;
    break;
  }
  if (d) closedir(d);
  if (!found) row_add(R_TITLE, 0, "Power", NULL);
  int k = prof_index();
  if (k >= 0) {
    char t[96];
    snprintf(t, sizeof t, "Power mode: %s", PROF[k][1]);
    row_add(R_SEP, 0, NULL, NULL);
    row_add(R_TEXT, 0, t, NULL);
    row_add(R_STEPS, 10, NULL, NULL)->val = k;
  }
  {
    int n0 = P.n;
    row_add(R_SEP, 0, NULL, NULL);
    row_add(R_TEXT, 0, "Brightness", NULL);
    int n1 = P.n;
    brightness_row(true);
    if (P.n == n1) P.n = n0; /* sin pantalla con brillo: fuera el titulo */
  }
  if (G.gamma_name) row_add(R_TOGGLE, 30, "Night light", NULL)->on = S.night; /* junto al brillo: colores calidos de noche */
  row_add(R_LINK, 20, "Power & sleep settings", NULL);
}
void set_brightness(int pct) {
  if (!P.bl[0] || P.bl_max <= 0) return;
  long v = MAX(1, P.bl_max * pct / 100);
  sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto",
                           "org.freedesktop.login1.Session", "SetBrightness", NULL, NULL, "ssu", "backlight", P.bl, (uint32_t)v);
}
static int profile_set(sd_bus_message *m, void *u, sd_bus_error *e) { if (P.open && P.kind == PANE_BAT) pane_rebuild(); return 0; }
void battery_act(Row *r, int part) {
  if (r->id == 10) { bus_set(PP, PP_PATH, PP, "ActiveProfile", profile_set, "s", PROF[CLAMP(r->val, 0, 2)][0]); return; }
  else if (r->id == 20) { pane_close(); open_settings("Power"); return; }
  else if (r->id == 30) settings_set("display", "night_light", S.night ? "false" : "true");
  pane_rebuild();
}
