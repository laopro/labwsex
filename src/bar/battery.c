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
/* ahorro de bateria (Windows 10): al bajar de S.saver % sin cargador, perfil de bajo consumo y brillo 30 % menos; al conectar el
 * cargador vuelve lo de antes, si no lo cambiaste mientras. El perfil se pide prestado (HoldProfile): el elegido no se pierde, ni
 * apagando la compu. El brillo si lo guarda el sistema ya bajado: el de antes se anota en ~/.config/labwc/saver */
static int saver = -1; /* -1: recien abierta la barra */
static int by_hand = -1; /* prendido (1) o apagado (0) desde el panel, hasta enchufarla; -1: lo decide el porcentaje */
static uint32_t saver_hold;
static uintptr_t saver_turn; /* cual pedido de perfil vale: prender y apagar seguido deja respuestas atrasadas */
#define PP "org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles"
static void saver_release(void) {
  if (saver_hold) sd_bus_call_method_async(G.sys, NULL, PP, "ReleaseProfile", NULL, NULL, "u", saver_hold);
  saver_hold = 0;
  saver_turn++;
}
static int saver_held(sd_bus_message *m, void *u, sd_bus_error *e) {
  uint32_t id;
  if (sd_bus_message_is_method_error(m, NULL) || sd_bus_message_read(m, "u", &id) <= 0) return 0;
  if ((uintptr_t)u == saver_turn) saver_hold = id;
  else sd_bus_call_method_async(G.sys, NULL, PP, "ReleaseProfile", NULL, NULL, "u", id); /* ya se apago antes de la respuesta */
  return 0;
}
static void battery_icon(struct BatState *b) {
  int lv = CLAMP((b->pct + 5) / 10 * 10, 0, 100);
  const char *c = b->plugged ? "-charging" : "";
  snprintf(b->icon[0], sizeof b->icon[0], "battery-%03d%s%s", lv, c, b->saver ? "-profile-powersave" : ""); /* con una hoja, como Windows */
  snprintf(b->icon[1], sizeof b->icon[1], "battery-level-%d%s-symbolic", lv, c);
}
static void saver_set_on(bool on, bool tell) {
  if (on == saver || !G.sys) return;
  saver = bat.saver = on;
  battery_icon(&bat);
  bar_dirty_all();
  pane_power_changed();
  char dev[64] = "", old[64], *was = read_in(G.cfg, "saver"), t[128];
  long max, before, low, now = backlight_get(dev, sizeof dev, &max);
  if (on) {
    sd_bus_call_method_async(G.sys, NULL, PP, "HoldProfile", saver_held, (void *)saver_turn, "sss", "power-saver", "Battery saver", "labwsex");
    if (!was) { /* si ya estaba anotado, sigue bajado desde antes de reiniciar */
      if (now > 1) {
        low = MAX(1, now * 7 / 10);
        snprintf(t, sizeof t, "%s %ld %ld\n", dev, now, low);
        if (save_cfg("saver", t)) backlight_set(dev, low);
      }
      if (tell) notify_local("Power", "battery-low", "Battery saver is on", "Brightness was lowered and the computer is saving power until you plug it in.");
    }
  } else {
    saver_release();
    power_mode_apply();
    if (was) {
      if (sscanf(was, "%63s %ld %ld", old, &before, &low) == 3 && !strcmp(dev, old) && labs(now - low) <= MAX(1, max / 100)) backlight_set(dev, before);
      char *p = path_join(G.cfg, "saver");
      unlink(p);
      free(p);
    }
  }
  free(was);
}
static void battery_warn(void) {
  int pct = bat.pct;
  static int limit = -1;
  if (bat.plugged || limit != S.saver) by_hand = -1;
  limit = S.saver;
  saver_set_on(!bat.plugged && (by_hand >= 0 ? by_hand : S.saver && pct <= S.saver), by_hand < 0 && S.saver < 100);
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
bool battery_saver(void) { return saver == 1; }
void battery_saver_set(bool on) {
  if (!on_battery() || on == battery_saver()) return;
  by_hand = on;
  battery_warn();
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
      now.saver = bat.saver && !now.plugged;
      battery_icon(&now);
    }
    free(type); free(scope); free(cap); free(st);
  }
  if (d) closedir(d);
  bool was = on_battery();
  if (memcmp(&now, &bat, sizeof bat)) { bat = now; bar_dirty_all(); }
  static bool known; /* al abrir la barra tambien se pone el modo: pudo cambiar el cargador con la compu apagada */
  if (on_battery() != was) idle_reload(); /* con bateria la pantalla se apaga y suspende antes */
  if (on_battery() != was || !known) power_mode_apply();
  if (on_battery() != was && known) lid_changed();
  known = true;
  if (bat.have) battery_warn();
}
