/* bar/battery.c: bateria: icono, porcentaje, avisos de bateria baja y critica, ahorro de bateria (brillo y perfil) */
#include "bar/bar.h"

char bat_text[32], bat_icon[2][48], bat_pct_text[8];
bool bat_low, have_bat;

/* ---------- lecturas del sistema ---------- */
char *first_line(const char *path) {
  char *s = read_file(path, NULL);
  if (s) s[strcspn(s, "\n")] = 0;
  return s;
}
/* aviso de bateria baja (una vez por descarga) y, en nivel critico, suspender/hibernar/apagar al minuto */
static bool warned_low, warned_crit;
static sd_event_source *crit_timer;
static int bat_pct = 100;
static bool bat_chg = true;
static const char *crit_word(void) {
  const char *a = S.bat_action;
  return !strcmp(a, "hibernate") ? (can_hibernate() ? "hibernate" : "sleep") : !strcmp(a, "poweroff") ? "shut down" : !strcmp(a, "none") ? NULL : "sleep";
}
static int crit_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  crit_timer = NULL;
  bar_refresh_battery();
  if (!bat_chg && S.bat_crit && bat_pct <= S.bat_crit && crit_word()) power_do(S.bat_action);
  return 0;
}
/* ahorro de bateria (Windows 10): al bajar de S.saver % sin cargador, perfil de bajo consumo y brillo 30 % menos;
 * al conectar el cargador se devuelve lo que habia (si no lo cambiaste mientras) */
static bool saver_on;
static char saver_prof[24];
static long saver_bl = -1, saver_set = -1;
static char saver_dev[64];
static long bl_read(char *dev, size_t dn, long *max) {
  DIR *d = opendir("/sys/class/backlight");
  struct dirent *e;
  long cur = -1;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
    char *c = first_line(p);
    snprintf(p, sizeof p, "/sys/class/backlight/%s/max_brightness", e->d_name);
    char *m = first_line(p);
    if (c && m) { cur = atol(c); *max = atol(m); snprintf(dev, dn, "%s", e->d_name); }
    free(c); free(m);
    if (cur >= 0) break;
  }
  if (d) closedir(d);
  return cur;
}
static void bl_set(const char *dev, long v) {
  sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                           "SetBrightness", NULL, NULL, "ssu", "backlight", dev, (uint32_t)v);
}
#define PPD "org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles"
static void saver_set_on(bool on) {
  if (on == saver_on || !G.sys) return;
  saver_on = on;
  char *cur = NULL;
  sd_bus_get_property_string(G.sys, PPD, "ActiveProfile", NULL, &cur);
  long max = 0, bl;
  char dev[64] = "";
  if (on) {
    snprintf(saver_prof, sizeof saver_prof, "%s", cur ? cur : "");
    if (cur && strcmp(cur, "power-saver")) sd_bus_set_property(G.sys, PPD, "ActiveProfile", NULL, "s", "power-saver");
    saver_bl = saver_set = -1;
    if ((bl = bl_read(dev, sizeof dev, &max)) > 1 && max > 0) {
      saver_bl = bl; saver_set = MAX(1, bl * 7 / 10);
      snprintf(saver_dev, sizeof saver_dev, "%s", dev);
      bl_set(dev, saver_set);
    }
    notify_local("battery-low", "Battery saver is on", "Brightness was lowered and the computer is saving power until you plug it in.");
  } else {
    if (cur && saver_prof[0] && !strcmp(cur, "power-saver") && strcmp(saver_prof, "power-saver"))
      sd_bus_set_property(G.sys, PPD, "ActiveProfile", NULL, "s", saver_prof);
    if (saver_bl > 0 && (bl = bl_read(dev, sizeof dev, &max)) >= 0 && labs(bl - saver_set) <= MAX(1, max / 100) && !strcmp(dev, saver_dev))
      bl_set(dev, saver_bl); /* solo si no moviste el brillo */
    saver_bl = saver_set = -1;
  }
  free(cur);
}
static void battery_warn(int pct, bool chg) {
  bat_pct = pct; bat_chg = chg;
  if (G.on_bat != !chg) { G.on_bat = !chg; idle_reload(); } /* con bateria la pantalla se apaga y suspende antes */
  if (!chg && S.saver && pct <= S.saver) saver_set_on(true);
  else if (chg) saver_set_on(false);
  if (chg) {
    warned_low = warned_crit = false;
    if (crit_timer) { sd_event_source_disable_unref(crit_timer); crit_timer = NULL; }
    return;
  }
  char b[160];
  if (S.bat_crit && pct <= S.bat_crit && !warned_crit) {
    warned_crit = warned_low = true;
    const char *w = crit_word();
    if (w) snprintf(b, sizeof b, "%d%% left. The computer will %s in 1 minute unless you plug it in.", pct, w);
    else snprintf(b, sizeof b, "%d%% left. Plug in your charger now.", pct);
    notify_urgent("battery-caution", "Battery critically low", b);
    if (w && !crit_timer) crit_timer = timer_after(60000, crit_fire, NULL);
  } else if (S.bat_low && pct <= S.bat_low && !warned_low) {
    warned_low = true;
    snprintf(b, sizeof b, "%d%% left. Plug in your charger.", pct);
    notify_urgent("battery-low", "Battery low", b);
  }
}
void bar_refresh_battery(void) {
  DIR *d = opendir("/sys/class/power_supply");
  struct dirent *e;
  char p[300], s[32] = "";
  bool low = false, found = false;
  while (d && !found && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
    char *t = first_line(p);
    if (t && !strcmp(t, "Battery")) {
      snprintf(p, sizeof p, "/sys/class/power_supply/%s/scope", e->d_name);
      char *scope = first_line(p); /* "Device" = raton o mando, no la bateria del equipo */
      if (!scope || strcmp(scope, "Device")) {
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/capacity", e->d_name);
        char *cap = first_line(p);
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/status", e->d_name);
        char *st = first_line(p);
        if (cap) {
          int c = atoi(cap);
          bool chg = st && (!strcmp(st, "Charging") || !strcmp(st, "Full"));
          snprintf(s, sizeof s, "%s %d%%", chg ? "Chg" : "Bat", c);
          int lv = CLAMP((c + 5) / 10 * 10, 0, 100);
          snprintf(bat_icon[0], sizeof bat_icon[0], "battery-%03d%s", lv, chg ? "-charging" : "");
          snprintf(bat_icon[1], sizeof bat_icon[1], "battery-level-%d%s-symbolic", lv, chg ? "-charging" : "");
          snprintf(bat_pct_text, sizeof bat_pct_text, "%d%%", c);
          low = !chg && c <= MAX(S.bat_low, 15);
          battery_warn(c, chg);
          on_battery = st && !strcmp(st, "Discharging");
          found = true;
        }
        free(cap); free(st);
      }
      free(scope);
    }
    free(t);
  }
  if (d) closedir(d);
  if (found != have_bat || low != bat_low || strcmp(s, bat_text)) {
    have_bat = found; bat_low = low;
    snprintf(bat_text, sizeof bat_text, "%s", s);
    bar_dirty_all();
  }
}
