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
    bool chg = st && !strcmp(st, "Charging");
    int m = chg || (st && !strcmp(st, "Discharging")) ? battery_minutes(chg) : 0, hh = m / 60, mm = m % 60;
    if (st && !strcmp(st, "Full")) snprintf(sub, sizeof sub, "Fully charged");
    else if (chg && m > 0) {
      if (hh) snprintf(sub, sizeof sub, "Charging · %d h %d min until full", hh, mm);
      else snprintf(sub, sizeof sub, "Charging · %d min until full", mm);
    }
    else if (chg) snprintf(sub, sizeof sub, "Charging");
    else if (st && !strcmp(st, "Discharging") && m > 0) {
      if (hh) snprintf(sub, sizeof sub, "%d h %d min remaining", hh, mm);
      else snprintf(sub, sizeof sub, "%d min remaining", mm);
    }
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
    snprintf(t, sizeof t, on_battery() ? "Power mode (on battery): %s" : found ? "Power mode (plugged in): %s" : "Power mode: %s", PROF[k][1]);
    row_add(R_SEP, 0, NULL, NULL);
    row_add(R_TEXT, 0, t, NULL);
    row_add(R_STEPS, 10, NULL, NULL)->val = k;
  }
  if (on_battery()) row_add(R_TOGGLE, 40, "Battery saver", NULL)->on = battery_saver(); /* hasta enchufarla */
  long cur = backlight_get(P.bl, sizeof P.bl, &P.bl_max);
  if (cur >= 0) {
    row_add(R_SEP, 0, NULL, NULL);
    row_add(R_TEXT, 0, "Brightness", NULL);
    Row *r = row_add(R_SLIDER, 1, NULL, NULL);
    r->val = (int)((cur * 100 + P.bl_max / 2) / P.bl_max);
    snprintf(r->icon, sizeof r->icon, "display-brightness-symbolic");
  }
  if (G.gamma_name) row_add(R_TOGGLE, 30, "Night light", NULL)->on = S.night; /* junto al brillo: colores calidos de noche */
  row_add(R_LINK, 20, "Power & sleep settings", NULL);
}
void set_brightness(int pct) {
  if (!P.bl[0] || P.bl_max <= 0) return;
  backlight_set(P.bl, MAX(1, P.bl_max * pct / 100));
}
void pane_power_changed(void) { if (P.open && P.kind == PANE_BAT) pane_rebuild(); }
void battery_act(Row *r, int part) {
  if (r->id == 10) {
    int was = battery_saver() ? -1 : prof_index(); /* con el ahorro puesto, el modo que se lee es el suyo */
    power_mode_choose(PROF[CLAMP(r->val, 0, 2)][0], was < 0 ? NULL : PROF[was][0]);
    return;
  }
  else if (r->id == 20) { pane_close(); open_settings("Power"); return; }
  else if (r->id == 40) { battery_saver_set(!battery_saver()); return; }
  else if (r->id == 30) settings_set("display", "night_light", S.night ? "false" : "true");
  pane_rebuild();
}
