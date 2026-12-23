/* core/conf.c: leer y cambiar ~/.config/labwc/settings.ini. Los ajustes estan en core/settings.def */
#include "shell.h"
#include <stddef.h>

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
static uint32_t lighten(uint32_t c, int part) { /* part/18 del camino hacia el blanco */
  uint32_t r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
  r += (255 - r) * part / 18; g += (255 - g) * part / 18; b += (255 - b) * part / 18;
  return 0xff000000u | r << 16 | g << 8 | b;
}

/* que rehacer cuando cambia un ajuste */
enum { FX_PREVIEW = 1, FX_FONTS = 2, FX_ICONS = 4, FX_BARS = 8, FX_BAR_SYNC = 16, FX_DESK_LOAD = 32, FX_DESK_DRAW = 64, FX_IDLE = 128,
       FX_NOTIFY = 256, FX_NIGHT = 512 };
typedef enum { T_BOOL, T_IS, T_NUM, T_TEXT } Type;
static const struct {
  char section[14], key[27], text[10]; /* text: de fabrica (T_TEXT) o el valor buscado (T_IS). Sin punteros: memoria compartible */
  uint16_t at, size, fx;
  int16_t def, lo, hi;
  uint8_t type;
} TABLE[] = {
#define AT(f) .at = offsetof(struct Settings, f), .size = sizeof S.f
#define BOOL(f, sec, k, d, x) {sec, k, AT(f), .fx = x, .def = d, .type = T_BOOL},
#define IS(f, sec, k, v, x) {sec, k, v, AT(f), .fx = x, .type = T_IS},
#define NUM(f, sec, k, d, l, h, x) {sec, k, AT(f), .fx = x, .def = d, .lo = l, .hi = h, .type = T_NUM},
#define TEXT(f, n, sec, k, d, x) {sec, k, d, AT(f), .fx = x, .type = T_TEXT},
#include "core/settings.def"
};
static bool as_bool(const char *v, bool def) {
  if (v && (!strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcmp(v, "1"))) return true;
  if (v && (!strcasecmp(v, "false") || !strcasecmp(v, "no") || !strcmp(v, "0"))) return false;
  return def;
}
static int as_num(const char *v, int def, int lo, int hi) {
  if (!v || !*v) return def;
  char *end;
  errno = 0;
  long n = strtol(v, &end, 10);
  return errno || *end ? def : CLAMP(n, lo, hi);
}
static void read_all(void) {
  for (size_t i = 0; i < sizeof TABLE / sizeof *TABLE; i++) {
    void *p = (char *)&S + TABLE[i].at;
    const char *v = get(TABLE[i].section, TABLE[i].key);
    switch ((Type)TABLE[i].type) {
    case T_BOOL: *(bool *)p = as_bool(v, TABLE[i].def); break;
    case T_IS: *(bool *)p = v && !strcmp(v, TABLE[i].text); break;
    case T_NUM: *(int *)p = as_num(v, TABLE[i].def, TABLE[i].lo, TABLE[i].hi); break;
    case T_TEXT: snprintf(p, TABLE[i].size, "%s", v ? v : TABLE[i].text); break;
    }
  }
  const char *a = get("appearance", "accent");
  unsigned c;
  S.accent = a && *a == '#' && strlen(a) >= 7 && sscanf(a + 1, "%6x", &c) == 1 ? 0xff000000u | c : 0xff0078d4;
  S.accent_hi = lighten(S.accent, 2);
  S.link = lighten(S.accent, 8); /* texto: con el acento tal cual casi no se leia sobre el gris */
  static const char *const MK[] = {"ram", "cpu", "net", "temp", "freq"}, *const MD[] = {"RAM", "CPU", "NET", "", ""};
  for (int i = 0; i < 5; i++) {
    char k[32];
    snprintf(k, sizeof k, "meter_%s", MK[i]);
    S.meter[i] = as_bool(get("bar", k), false);
    snprintf(k, sizeof k, "meter_%s_text", MK[i]);
    const char *v = get("bar", k); /* vacio = solo la barrita */
    snprintf(S.meter_text[i], sizeof S.meter_text[i], "%s", v ? v : MD[i]);
  }
}
static int changes(const struct Settings *old) {
  int fx = old->accent != S.accent ? FX_DESK_DRAW | FX_NOTIFY : 0;
  for (size_t i = 0; i < sizeof TABLE / sizeof *TABLE; i++) {
    const char *a = (const char *)old + TABLE[i].at, *b = (const char *)&S + TABLE[i].at;
    if (TABLE[i].type == T_TEXT ? strcmp(a, b) : memcmp(a, b, TABLE[i].size)) fx |= TABLE[i].fx;
  }
  return fx;
}
void settings_load(void) {
  struct Settings old = S;
  char *p = path_join(G.cfg, "settings.ini");
  ini = read_file(p, NULL);
  if (!ini || !*ini) { /* se perdio o quedo vacio: volver al respaldo */
    char *bak = path_join(G.cfg, "settings.ini.bak"), *b = read_file(bak, NULL);
    if (b && *b) { free(ini); ini = b; b = NULL; save_private(p, ini); }
    free(b); free(bak);
  }
  free(p);
  read_all();
  free(ini);
  ini = NULL;
  if (getenv("LABWC_SAFE_MODE")) {
    S.task_thumbnails = S.desk_icons = false;
    S.font_px = 13;
    S.icon_theme[0] = 0;
  }
  if (!old.bar_h) return; /* primera lectura: todavia no hay nada creado */
  int fx = changes(&old);
  if (fx & FX_PREVIEW) preview_reset();
  if (fx & FX_FONTS) fonts_reset();
  if (fx & FX_ICONS) icons_reset();
  if (fx & FX_BARS) { bars_rebuild(); desk_screen(); }
  if (fx & FX_BAR_SYNC) bars_sync();
  if (fx & FX_DESK_LOAD) desk_reload(); else if (fx & FX_DESK_DRAW) desk_redraw();
  if (fx & FX_IDLE) idle_reload();
  if (memcmp(old.meter, S.meter, sizeof S.meter)) bar_meters_changed();
  if (fx & FX_NOTIFY) notify_settings_changed();
  if (fx & FX_NIGHT) night_apply();
  bar_dirty_all();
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
}
