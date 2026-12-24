/* bar/battery.c: bateria: icono, porcentaje, avisos de bateria baja y critica, ahorro de bateria (brillo y perfil) */
#include "bar/bar.h"

struct BatState bat;
bool on_battery(void) { return bat.have && !bat.plugged; }

/* aviso de bateria baja (una vez por descarga) y, en nivel critico, suspender/hibernar/apagar al minuto */
static bool warned_low, warned_crit;
static sd_event_source *crit_timer;
static const char *crit_word(void) {
  const char *a = S.bat_action;
  return !strcmp(a, "hibernate") ? (can_hibernate() ? "hibernate" : "sleep") : !strcmp(a, "poweroff") ? "shut down" : !strcmp(a, "none") ? NULL : "sleep";
}
static int crit_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  crit_timer = NULL;
  bar_refresh_battery();
  if (on_battery() && S.bat_crit && bat.pct <= S.bat_crit && crit_word()) power_do(S.bat_action);
  return 0;
}
/* ahorro de bateria (Windows 10): al bajar de S.saver % sin cargador, perfil de bajo consumo y brillo 30 % menos;
 * al conectar el cargador se devuelve lo que habia (si no lo cambiaste mientras) */
static bool saver_on;
static char saver_prof[24];
static long saver_bl = -1, saver_set = -1;
static char saver_dev[64];
#define PP "org.freedesktop.UPower.PowerProfiles"
#define PP_PATH "/org/freedesktop/UPower/PowerProfiles"
static void saver_set_on(bool on) {
  if (on == saver_on || !G.sys) return;
  saver_on = on;
  char *cur = NULL;
  sd_bus_get_property_string(G.sys, PP, PP_PATH, PP, "ActiveProfile", NULL, &cur);
  long max = 0, bl;
  char dev[64] = "";
  if (on) {
    snprintf(saver_prof, sizeof saver_prof, "%s", cur ? cur : "");
    if (cur && strcmp(cur, "power-saver")) bus_set(PP, PP_PATH, PP, "ActiveProfile", NULL, "s", "power-saver");
    saver_bl = saver_set = -1;
    if ((bl = backlight_get(dev, sizeof dev, &max)) > 1 && max > 0) {
      saver_bl = bl; saver_set = MAX(1, bl * 7 / 10);
      snprintf(saver_dev, sizeof saver_dev, "%s", dev);
      backlight_set(dev, saver_set);
    }
    notify_local("Power", "battery-low", "Battery saver is on", "Brightness was lowered and the computer is saving power until you plug it in.");
  } else {
    if (cur && saver_prof[0] && !strcmp(cur, "power-saver") && strcmp(saver_prof, "power-saver"))
      bus_set(PP, PP_PATH, PP, "ActiveProfile", NULL, "s", saver_prof);
    if (saver_bl > 0 && (bl = backlight_get(dev, sizeof dev, &max)) >= 0 && labs(bl - saver_set) <= MAX(1, max / 100) && !strcmp(dev, saver_dev))
      backlight_set(dev, saver_bl); /* solo si no moviste el brillo */
    saver_bl = saver_set = -1;
  }
  free(cur);
}
static void battery_warn(void) {
  int pct = bat.pct;
  if (bat.plugged) saver_set_on(false);
  else if (S.saver && pct <= S.saver) saver_set_on(true);
  if (bat.plugged) {
    warned_low = warned_crit = false;
    crit_timer = sd_event_source_disable_unref(crit_timer);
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
int battery_minutes(bool charging) { /* lo que falta para llenarse o vaciarse, segun UPower (0: no se sabe) */
  int64_t sec = 0;
  if (G.sys) sd_bus_get_property_trivial(G.sys, "org.freedesktop.UPower", "/org/freedesktop/UPower/devices/DisplayDevice", "org.freedesktop.UPower.Device",
                                         charging ? "TimeToFull" : "TimeToEmpty", NULL, 'x', &sec);
  return (int)(sec / 60);
}
void bar_refresh_battery(void) {
  DIR *d = opendir("/sys/class/power_supply");
  struct dirent *e;
  struct BatState now = {0};
  while (d && !now.have && (e = readdir(d))) {
    if (e->d_name[0] == '.') continue;
    char p[300];
    snprintf(p, sizeof p, "/sys/class/power_supply/%s", e->d_name);
    char *type = line_of(p, "type"), *scope = line_of(p, "scope"), *cap = line_of(p, "capacity"), *st = line_of(p, "status");
    if (type && !strcmp(type, "Battery") && cap && !(scope && !strcmp(scope, "Device"))) { /* "Device": un raton o un mando */
      now.have = true;
      now.pct = atoi(cap);
      now.plugged = !st || strcmp(st, "Discharging"); /* tambien "Not charging": enchufada con limite de carga */
      int lv = CLAMP((now.pct + 5) / 10 * 10, 0, 100);
      snprintf(now.icon[0], sizeof now.icon[0], "battery-%03d%s", lv, now.plugged ? "-charging" : "");
      snprintf(now.icon[1], sizeof now.icon[1], "battery-level-%d%s-symbolic", lv, now.plugged ? "-charging" : "");
    }
    free(type); free(scope); free(cap); free(st);
  }
  if (d) closedir(d);
  bool was = on_battery();
  if (memcmp(&now, &bat, sizeof bat)) { bat = now; bar_dirty_all(); }
  if (on_battery() != was) idle_reload(); /* con bateria la pantalla se apaga y suspende antes */
  if (bat.have) battery_warn();
}
