/* Ajustes de ~/.config/labwc/settings.ini: se leen al iniciar y cada vez que labwc-settings los guarda */
#include "shell.h"
#include <errno.h>
#include <unistd.h>

static bool save_private(const char *path, const char *text) {
  char *temp;
  if (asprintf(&temp, "%s.XXXXXX", path) < 0) return false;
  int fd = mkstemp(temp);
  FILE *f = fd < 0 ? NULL : fdopen(fd, "w");
  bool ok = false;
  if (f) {
    bool written = fputs(text, f) >= 0;
    ok = fclose(f) == 0 && written && rename(temp, path) == 0;
  } else if (fd >= 0) close(fd);
  if (!ok && fd >= 0) unlink(temp);
  free(temp);
  return ok;
}

struct Settings S;

static char *ini;
static const char *get(const char *section, const char *key) {
  static char val[256];
  const char *p = ini;
  bool in = false;
  size_t sl = strlen(section), kl = strlen(key);
  while (p && *p) {
    const char *e = p + strcspn(p, "\n");
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '[') in = !strncmp(p + 1, section, sl) && p[1 + sl] == ']';
    else if (in && !strncmp(p, key, kl) && (p[kl] == '=' || p[kl] == ' ')) {
      const char *q = strchr(p, '=');
      if (q && q < e) {
        q++;
        while (*q == ' ') q++;
        size_t n = MIN((size_t)(e - q), sizeof val - 1);
        memcpy(val, q, n);
        while (n && (val[n - 1] == ' ' || val[n - 1] == '\r')) n--;
        val[n] = 0;
        return val;
      }
    }
    p = *e ? e + 1 : e;
  }
  return NULL;
}
static int num(const char *s, const char *k, int def, int lo, int hi) {
  const char *v = get(s, k);
  if (!v || !*v) return def;
  char *end;
  errno = 0;
  long n = strtol(v, &end, 10);
  return errno || *end ? def : CLAMP(n, lo, hi);
}
static bool flag(const char *s, const char *k, bool def) {
  const char *v = get(s, k);
  if (v && (!strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcmp(v, "1"))) return true;
  if (v && (!strcasecmp(v, "false") || !strcasecmp(v, "no") || !strcmp(v, "0"))) return false;
  return def;
}
static uint32_t color(const char *s, const char *k, uint32_t def) {
  const char *v = get(s, k);
  unsigned c;
  return v && *v == '#' && strlen(v) >= 7 && sscanf(v + 1, "%6x", &c) == 1 ? 0xff000000u | c : def;
}
static uint32_t lighten(uint32_t c, int part) { /* part/18 del camino hacia el blanco */
  uint32_t r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
  r += (255 - r) * part / 18; g += (255 - g) * part / 18; b += (255 - b) * part / 18;
  return 0xff000000u | r << 16 | g << 8 | b;
}

void settings_load(void) {
  struct Settings old = S;
  char *p = path_join(G.cfg, "settings.ini");
  free(ini);
  ini = read_file(p, NULL);
  if (!ini || !*ini) { /* se perdio o quedo vacio: volver al respaldo */
    char *bak = path_join(G.cfg, "settings.ini.bak"), *b = read_file(bak, NULL);
    if (b && *b) { free(ini); ini = b; b = NULL; save_private(p, ini); }
    free(b); free(bak);
  }
  free(p);
  S.accent = color("appearance", "accent", 0xff0078d4);
  S.accent_hi = lighten(S.accent, 2);
  S.link = lighten(S.accent, 8); /* texto: con el acento tal cual casi no se leia sobre el gris */
  S.font_px = num("appearance", "font_px", 13, 10, 20);
  const char *pos = get("bar", "position");
  S.bar_top = pos && !strcmp(pos, "top");
  S.bar_h = num("bar", "height", 40, 28, 64);
  S.bar_all = flag("bar", "all_displays", true);
  S.clock24 = flag("bar", "clock_24h", false);
  S.show_date = flag("bar", "show_date", true);
  S.show_bt = flag("bar", "show_bluetooth", false);
  S.night = flag("display", "night_light", false);
  S.show_net = flag("bar", "show_network", true); /* apagados: van en la cajita ^ */
  S.show_vol = flag("bar", "show_volume", true);
  S.show_bat = flag("bar", "show_battery", true);
  S.show_layout = flag("bar", "show_layout", true);
  S.show_power = flag("bar", "show_power", false);
  S.show_desk = flag("bar", "show_desktop_button", true);
  S.tray_all = flag("bar", "tray_all", false); /* como Windows 10: los iconos nuevos van a la cajita */
  S.bar_compact = flag("bar", "compact", false);
  S.bat_pct = flag("bar", "battery_percent", false); /* el % junto al icono de la bateria */
  S.task_labels = flag("bar", "labels", true);  /* apagado: solo iconos, como Windows */
  S.task_thumbnails = flag("bar", "window_thumbnails", true);
  S.task_group = flag("bar", "combine", false); /* las ventanas de la misma app en un solo boton */
  const char *st = get("bar", "start_text"); /* vacio = sin texto; sin la clave = "Start" */
  snprintf(S.start_text, sizeof S.start_text, "%s", st ? st : "Start");
  static const char *const MK[] = {"ram", "cpu", "net", "temp", "freq"}, *const MD[] = {"RAM", "CPU", "NET", "", ""};
  for (int i = 0; i < 5; i++) {
    char k[32];
    snprintf(k, sizeof k, "meter_%s", MK[i]);
    S.meter[i] = flag("bar", k, false);
    snprintf(k, sizeof k, "meter_%s_text", MK[i]);
    const char *v = get("bar", k); /* vacio = solo la barrita */
    snprintf(S.meter_text[i], sizeof S.meter_text[i], "%s", v ? v : MD[i]);
  }
  S.desk_icons = flag("desktop", "show_icons", true);
  S.desk_trash = flag("desktop", "show_recycle_bin", true);
  st = get("bar", "start_icon");
  snprintf(S.start_icon, sizeof S.start_icon, "%s", st ? st : "");
  S.lock_min = num("power", "lock_minutes", 10, 0, 600);
  S.lock_dim = num("lock", "dim", 40, 0, 90);
  S.dim_idle = flag("power", "dim_before_lock", true);
  S.suspend_min = num("power", "suspend_minutes", 30, 0, 600);
  S.suspend_min_bat = num("power", "suspend_minutes_battery", 15, 0, 600);
  S.screen_min = num("power", "screen_off_minutes", 10, 0, 600);
  S.screen_min_bat = num("power", "screen_off_minutes_battery", 5, 0, 600);
  S.saver = num("battery", "saver", 20, 0, 50);
  S.bat_low = num("battery", "low", 15, 0, 50);
  S.bat_crit = num("battery", "critical", 5, 0, 30);
  S.hib_after = num("power", "hibernate_after", 0, 0, 1440);
  const char *pb = get("power", "button");
  snprintf(S.power_button, sizeof S.power_button, "%s", pb ? pb : "menu");
  const char *ba = get("battery", "critical_action");
  snprintf(S.bat_action, sizeof S.bat_action, "%s", ba ? ba : "suspend");
  S.notif_history = num("notifications", "history", 20, 0, 20);
  const char *muted = get("notifications", "muted");
  snprintf(S.muted, sizeof S.muted, "%s", muted ? muted : "");
  S.notif_timeout = num("notifications", "timeout", 6, 1, 60);
  const char *np = get("notifications", "position");
  S.notif_top = np && !strcmp(np, "top-right");
  S.clip_max = num("clipboard", "max_items", 25, 5, 500);
  S.clip_keep = flag("clipboard", "keep_after_restart", true);
  S.clip_paste = flag("clipboard", "auto_paste", true);
  S.clip_rows = num("clipboard", "rows", 8, 4, 14);
  S.menu_rows = num("start_menu", "rows", 10, 5, 16);
  S.menu_width = num("start_menu", "width", 320, 280, 900); /* lista; los mosaicos anclados van aparte */
  S.menu_frequent = flag("start_menu", "most_used_first", true);
  const char *it = get("appearance", "icon_theme");
  snprintf(S.icon_theme, sizeof S.icon_theme, "%s", it ? it : "");
  free(ini);
  ini = NULL;
  if (getenv("LABWC_SAFE_MODE")) {
    S.task_thumbnails = S.desk_icons = false;
    S.font_px = 13;
    S.icon_theme[0] = 0;
  }
  if (!old.bar_h) return; /* primera lectura: todavia no hay nada creado */
  if (old.task_thumbnails != S.task_thumbnails) preview_reset();
  if (old.font_px != S.font_px) fonts_reset();
  if (strcmp(old.icon_theme, S.icon_theme)) icons_reset();
  if (old.bar_top != S.bar_top || old.bar_h != S.bar_h) { bars_rebuild(); desk_screen(); }
  if (old.bar_all != S.bar_all) bars_sync();
  if (old.desk_icons != S.desk_icons || old.desk_trash != S.desk_trash) desk_reload();
  else if (old.font_px != S.font_px || old.accent != S.accent || strcmp(old.icon_theme, S.icon_theme)) desk_redraw();
  if (old.lock_min != S.lock_min || old.suspend_min != S.suspend_min || old.dim_idle != S.dim_idle || old.suspend_min_bat != S.suspend_min_bat ||
      old.screen_min != S.screen_min || old.screen_min_bat != S.screen_min_bat)
    idle_reload();
  if (memcmp(old.meter, S.meter, sizeof S.meter)) bar_meters_changed();
  if (old.notif_history != S.notif_history || old.notif_top != S.notif_top || old.accent != S.accent || old.font_px != S.font_px) notify_settings_changed();
  bar_dirty_all();
  if (S.night != old.night) night_apply();
}

/* cambia una clave de settings.ini (la barra la usa al arrastrar el Bluetooth a/desde la cajita) */
void settings_set(const char *section, const char *key, const char *val) {
  char *path = path_join(G.cfg, "settings.ini"), *cur = read_file(path, NULL); /* el archivo, no la copia de settings_load (ya liberada) */
  bool gone = !cur && access(path, F_OK) != 0;
  free(path);
  if (!cur && !gone) return; /* no se pudo leer: mejor no tocarlo */
  size_t sl = strlen(section), kl = strlen(key), n = cur ? strlen(cur) : 0;
  char *o = malloc(n + sl + kl + strlen(val) + 8), *d = o;
  bool in = false, done = false;
  for (const char *p = cur; p && *p;) {
    const char *e = p + strcspn(p, "\n"), *t = p;
    while (*t == ' ' || *t == '\t') t++;
    if (*t == '[') {
      if (in && !done) { d += sprintf(d, "%s=%s\n", key, val); done = true; }
      in = !strncmp(t + 1, section, sl) && t[1 + sl] == ']';
    } else if (in && !done && !strncmp(t, key, kl) && (t[kl] == '=' || t[kl] == ' ')) {
      d += sprintf(d, "%s=%s\n", key, val); done = true; p = *e ? e + 1 : e; continue;
    }
    memcpy(d, p, e - p); d += e - p; *d++ = '\n';
    p = *e ? e + 1 : e;
  }
  if (!done) d += in ? sprintf(d, "%s=%s\n", key, val) : sprintf(d, "%s[%s]\n%s=%s\n", d > o ? "\n" : "", section, key, val);
  *d = 0;
  char *p = path_join(G.cfg, "settings.ini");
  if (cur && *cur) { /* respaldo: la version anterior queda en settings.ini.bak */
    char *bak = path_join(G.cfg, "settings.ini.bak");
    save_private(bak, cur);
    free(bak);
  }
  if (!save_private(p, o)) notify_local("dialog-error", "Settings could not be saved", "Check space and permissions.");
  free(p); free(o); free(cur);
  settings_load();
  bar_dirty_all();
}
