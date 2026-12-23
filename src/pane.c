/* Paneles dentro de labwc-shell (sin GTK ni procesos aparte): se dibujan como un popup pegado a la barra.
 * Bateria/brillo/perfil, avisos, sonido, Bluetooth y Wi-Fi. Al cerrarlos no queda nada en memoria
 * (el teclado solo se pide mientras se escribe una contrasena). */
#include "shell.h"
#include <time.h>
#include <signal.h>
#include <poll.h>
#include <math.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

extern char **environ;

/* R_STEPS: deslizador con paradas (modo de energia);
 * R_HEAD: renglon que despliega una lista (dispositivo de sonido); R_LINK: texto azul; R_BTNS: botones a la derecha;
 * R_CAL: el mes del calendario */
enum { R_TITLE, R_TEXT, R_SLIDER, R_CHOICE, R_SEP, R_TOGGLE, R_ITEM, R_BUTTON, R_ENTRY, R_STEPS, R_HEAD, R_LINK, R_BTNS, R_CAL };
typedef struct {
  int k, id, val;
  int x, y, w, h; /* lugar (y sin desplazar; los de abajo, desde el inicio del pie) */
  bool on, trash, muted, busy, off; /* off: se ve apagada y no responde */
  char text[96], sub[160], icon[64], data[160];
} Row;

#define MAXROWS 64
static struct {
  bool open;
  int kind, n, hover, drag, scroll;
  int hpart;               /* que boton de la fila esta bajo el puntero (R_BTNS) */
  int body_h;
  bool expand, expand_in;  /* lista de salidas / de microfonos desplegada */
  char sel[96];            /* red Wi-Fi desplegada */
  Surf surf, *bar;
  int ax, aw, h;
  Row *r; /* MAXROWS filas, solo mientras el panel esta abierto */
  char status[96];
  /* bateria */
  char bl[64];
  long bl_max;
  /* Wi-Fi */
  char asking[96], pw[128];
  bool show_pw, kb;
  /* Bluetooth */
  char adapter[128];
  sd_event_source *scan_timer;
  int scan_ticks;
  bool bt_checked; /* ya se revisaron los audifonos conectados al abrir */
  sd_event_source *clock_timer;
  int selected_date;
  int cal; /* calendario: meses desde el actual */
} P = {.hover = -1, .drag = -1};

#define PW 360
#define PAD 12
#define MAXH 560
#define VAL_W 46
#define CAL_HEAD 52
#define CAL_WD 36
#define CAL_CELL 42
#define CAL_CW ((PW - 2 * PAD) / 7)

static void rebuild(void);

bool pane_open(void) { return P.open; }
int pane_kind(void) { return P.open ? P.kind : 0; }

/* ---------- filas ---------- */
static int row_h(int k) {
  switch (k) {
  case R_TITLE: return P.kind == PANE_CAL ? 60 : P.kind == PANE_PROJ ? 68 : P.kind == PANE_BAT ? 48 : 32;
  case R_TEXT: return 24;
  case R_LINK: return P.kind == PANE_CAL ? 30 : 24;
  case R_SLIDER: return 38;
  case R_ITEM: return P.kind == PANE_PROJ ? 76 : P.kind == PANE_LANG ? 64 : 44;
  case R_CHOICE: case R_HEAD: return 44;
  case R_TOGGLE: return 38;
  case R_BUTTON: case R_BTNS: return 40;
  case R_ENTRY: return 44;
  case R_STEPS: return 50;
  case R_CAL: return CAL_HEAD + CAL_WD + 6 * CAL_CELL + 4;
  default: return 13;
  }
}
/* acomoda las filas una bajo otra */
static void lay(void) {
  int y = PAD;
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    r->x = 0; r->w = PW; r->y = y; r->h = row_h(r->k);
    y += r->h;
  }
  P.body_h = y + PAD;
}
static int content_h(void) { return P.body_h; }
static int body_view(void) { return P.h; }
static int row_y(int i) { return P.r[i].y - P.scroll; }
static int row_at(int x, int y) {
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    int t = row_y(i);
    if (y >= t && y < t + r->h && x >= r->x && x < r->x + r->w) return i;
  }
  return -1;
}
static Row *add(int k, int id, const char *t, const char *s) {
  if (P.n >= MAXROWS) return &P.r[MAXROWS - 1];
  Row *r = &P.r[P.n++];
  memset(r, 0, sizeof *r);
  r->k = k;
  r->id = id;
  snprintf(r->text, sizeof r->text, "%s", t ? t : "");
  snprintf(r->sub, sizeof r->sub, "%s", s ? s : "");
  return r;
}
static void say(const char *s) {
  snprintf(P.status, sizeof P.status, "%s", s ? s : "");
  if (P.open) rebuild();
}

/* ---------- utilidades ---------- */
static char *line_of(const char *dir, const char *name) {
  char p[512];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  char *s = read_file(p, NULL);
  if (s) s[strcspn(s, "\n")] = 0;
  return s;
}
/* ejecuta y devuelve la salida (para datos que llegan en milisegundos al abrir el panel) */
char *run_out(const char *const argv[]) { return run_out_len(argv, NULL); }
char *run_out_len(const char *const argv[], size_t *outlen) {
  int p[2];
  if (pipe2(p, O_CLOEXEC)) return NULL;
  posix_spawn_file_actions_t fa;
  posix_spawnattr_t a;
  sigset_t none;
  sigemptyset(&none);
  posix_spawnattr_init(&a);
  posix_spawnattr_setsigmask(&a, &none);
  posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGMASK);
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid;
  int r = posix_spawnp(&pid, argv[0], &fa, &a, (char *const *)argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  posix_spawnattr_destroy(&a);
  close(p[1]);
  if (r) { close(p[0]); return NULL; }
  size_t n = 0, cap = 4096;
  char *b = malloc(cap);
  ssize_t k;
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  int64_t end = ts.tv_sec * 1000ll + ts.tv_nsec / 1000000 + 3000;
  for (;;) { /* 3 s como mucho: un programa trabado no congela la barra */
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t left = end - (ts.tv_sec * 1000ll + ts.tv_nsec / 1000000);
    struct pollfd pf = {p[0], POLLIN, 0};
    int pr = left > 0 ? poll(&pf, 1, (int)left) : 0;
    if (pr < 0 && errno == EINTR) continue;
    if (pr <= 0) { kill(pid, SIGKILL); break; }
    if ((k = read(p[0], b + n, cap - n - 1)) <= 0) break;
    n += k;
    if (cap - n < 512) b = realloc(b, cap *= 2);
  }
  close(p[0]);
  b[n] = 0;
  if (outlen) *outlen = n;
  while (waitpid(pid, NULL, 0) < 0 && errno == EINTR);
  return b;
}
static void run(const char *const argv[]) { spawn(argv, -1); }
static void after_cmd(const char *out, int st, void *u) {
  const char *ok = u;
  say(st == 0 ? ok : "Something went wrong");
  if (P.open) rebuild();
}

/* ================= bateria ================= */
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
  Row *r = add(R_SLIDER, 1, NULL, NULL);
  r->val = c ? (int)((atol(c) * 100 + P.bl_max / 2) / P.bl_max) : 50;
  if (icon) snprintf(r->icon, sizeof r->icon, "display-brightness-symbolic");
  free(c);
}
/* como Windows 10: porcentaje, tiempo que queda, modo de energia con paradas y brillo */
static void battery_rows(void) {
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
    Row *r = add(R_TITLE, 0, t, NULL);
    snprintf(r->icon, sizeof r->icon, "%s", chg ? "battery-good-charging-symbolic" : "battery-good-symbolic");
    add(R_TEXT, 0, sub, NULL);
    free(cap); free(st);
    found = true;
    break;
  }
  if (d) closedir(d);
  if (!found) add(R_TITLE, 0, "Power", NULL);
  int k = prof_index();
  if (k >= 0) {
    char t[96];
    snprintf(t, sizeof t, "Power mode: %s", PROF[k][1]);
    add(R_SEP, 0, NULL, NULL);
    add(R_TEXT, 0, t, NULL);
    add(R_STEPS, 10, NULL, NULL)->val = k;
  }
  {
    int n0 = P.n;
    add(R_SEP, 0, NULL, NULL);
    add(R_TEXT, 0, "Brightness", NULL);
    int n1 = P.n;
    brightness_row(true);
    if (P.n == n1) P.n = n0; /* sin pantalla con brillo: fuera el titulo */
  }
  if (G.gamma_name) add(R_TOGGLE, 30, "Night light", NULL)->on = S.night; /* junto al brillo: colores calidos de noche */
  add(R_LINK, 20, "Power & sleep settings", NULL);
}
static void set_brightness(int pct) {
  if (!P.bl[0] || P.bl_max <= 0) return;
  long v = MAX(1, P.bl_max * pct / 100);
  sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto",
                           "org.freedesktop.login1.Session", "SetBrightness", NULL, NULL, "ssu", "backlight", P.bl, (uint32_t)v);
}
static void set_profile(int k) { sd_bus_set_property(G.sys, PP, PP_PATH, PP, "ActiveProfile", NULL, "s", PROF[CLAMP(k, 0, 2)][0]); }
static void battery_act(Row *r, int part) {
  if (r->id == 10) set_profile(r->val);
  else if (r->id == 20) { pane_close(); open_settings("Power"); return; }
  else if (r->id == 30) settings_set("display", "night_light", S.night ? "false" : "true");
  rebuild();
}

/* ================= avisos ================= */
static char *rt_file(const char *n) { return path_join(G.rt, n); }
static long notif_mark(void) {
  char *p = rt_file("labwc-notif-cleared"), *s = read_file(p, NULL);
  long v = s ? atol(s) : 0;
  free(p); free(s);
  return v;
}
static bool dnd_on(void) {
  char *p = rt_file("labwc-dnd");
  bool on = !access(p, F_OK);
  free(p);
  return on;
}
/* para el menu del clic derecho del icono de avisos */
bool notif_dnd(void) { return dnd_on(); }
void notif_dnd_toggle(void) {
  char *p = rt_file("labwc-dnd");
  if (dnd_on()) unlink(p);
  else { int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) close(fd); }
  free(p);
  bar_dirty_all();
}
void notif_clear_all(void) {
  NoteView v[20];
  int n = notify_history(v, 20);
  long top = notif_mark();
  for (int i = 0; i < n; i++) top = MAX(top, (long)v[i].id);
  char *p = rt_file("labwc-notif-cleared");
  FILE *f = fopen(p, "we");
  if (f) { fprintf(f, "%ld", top); fclose(f); }
  free(p);
  bar_dirty_all();
}
typedef struct { char path[128], name[96], icon[48]; bool paired, connected; int battery; } BtDev;
#define NM "org.freedesktop.NetworkManager"
static void wifi_query(bool rescan_sync);
static int wifi_set_done(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (P.open && P.kind == PANE_NET) { wifi_query(true); rebuild(); }
  return 0;
}

/* ---------- calendario (clic en el reloj), como Windows 10: hora, fecha y el mes ---------- */
static void cal_schedule(void);
static int cal_tick(sd_event_source *src, uint64_t t, void *data) {
  P.clock_timer = sd_event_source_unref(src);
  if (P.open && P.kind == PANE_CAL) {
    surf_dirty(&P.surf);
    cal_schedule();
  }
  return 0;
}
static void cal_schedule(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  P.clock_timer = timer_after(1000 - ts.tv_nsec / 1000000, cal_tick, NULL);
}
static void cal_clock(Ctx *c, int y) {
  time_t now = time(NULL);
  struct tm tm;
  localtime_r(&now, &tm);
  char digits[32], suffix[32] = "";
  strftime(digits, sizeof digits, S.clock24 ? "%H:%M:%S" : "%I:%M:%S", &tm);
  if (!S.clock24) strftime(suffix, sizeof suffix, "%p", &tm);
  int w = text_px(c, 46, true, 22, y, 60, C_WHITE, digits + (!S.clock24 && digits[0] == '0'));
  if (*suffix && text_px_width(c, 19, false, suffix) <= PW - w - 48)
    text_px(c, 19, false, 32 + w, y + 22, 30, 0xffbcbcbc, suffix);
  else if (*suffix) text_draw(c, F_NORMAL, 32 + w, y + 21, 30, PW - w - 48, 0xffbcbcbc, suffix);
}
static void cal_rows(void) {
  time_t now = time(NULL);
  char date[96];
  strftime(date, sizeof date, "%A, %B %-d, %Y", localtime(&now));
  add(R_TITLE, 0, NULL, NULL);
  add(R_LINK, 1, date, NULL);
  add(R_SEP, 0, NULL, NULL);
  add(R_CAL, 2, NULL, NULL);
  add(R_SEP, 0, NULL, NULL);
  add(R_LINK, 3, "Date and time settings", NULL);
  if (!P.clock_timer) cal_schedule();
}
/* ---------- Proyectar (Win+P): lo hace el script "project" con wlr-randr ---------- */
static char proj_mode[12]; /* el modo actual: pc, dup, ext, second, none; vacio mientras se pregunta */
static const char *PROJ[][3] = {{"pc", "PC screen only", "@0"}, {"dup", "Duplicate", "@1"},
                                {"ext", "Extend", "@2"}, {"second", "Second screen only", "@3"}};
/* dibujo propio de cada modo (dos pantallas: llena = se usa, contorno = apagada); el tema de iconos no los tiene */
/* nombre del idioma como lo muestra Windows: lo usan este panel y la pantalla de bloqueo */
void layout_info(int i, const char **abbr, const char **name, const char **keyboard) {
  static const char *const names[][4] = {
    {"US","ENG","English (United States)","US"}, {"GB","ENG","English (United Kingdom)","United Kingdom"},
    {"LA","ESP","Spanish (Latin America)","Latin American"}, {"ES","ESP","Spanish (Spain)","Spanish"},
    {"FR","FRA","French (France)","French"}, {"DE","DEU","German (Germany)","German"},
    {"IT","ITA","Italian (Italy)","Italian"}, {"PT","POR","Portuguese (Portugal)","Portuguese"},
    {"BR","POR","Portuguese (Brazil)","Brazilian"}, {"RU","РУС","Russian","Russian"}
  };
  const char *code = layout_code(i);
  *abbr = *name = *keyboard = code;
  for (size_t j = 0; code && j < sizeof names / sizeof *names; j++)
    if (!strcmp(code, names[j][0])) { *abbr = names[j][1]; *name = names[j][2]; *keyboard = names[j][3]; return; }
}
static void language_rows(void) {
  for (int i = 0; layout_code(i); i++) {
    const char *code = layout_code(i), *abbr, *name, *keyboard;
    layout_info(i, &abbr, &name, &keyboard);
    Row *r = add(R_ITEM, i + 1, name, NULL);
    snprintf(r->icon, sizeof r->icon, "%s", abbr);
    snprintf(r->sub, sizeof r->sub, "%s keyboard", keyboard);
    r->on = !strcmp(code, bar_layout_name());
  }
  add(R_SEP, 0, NULL, NULL);
  add(R_LINK, 100, "Language preferences", NULL);
}
static void proj_glyph(Ctx *c, int x, int y, int mode, uint32_t col) {
  for (int i = 0; i < 2; i++) {
    int sx = x + i * 23;
    bool active = mode == 1 || mode == 2 || (mode == 0 ? !i : i);
    fill(c, sx, y, 21, 16, col);
    fill(c, sx + 2, y + 2, 17, 12, active ? C_ACCENT : C_BG);
    fill(c, sx + 9, y + 16, 3, 3, col);
    fill(c, sx + 5, y + 19, 11, 1, col);
    if (active) text_draw(c, F_NORMAL, sx + 7, y, 16, 0, C_WHITE, mode == 1 || !i ? "1" : "2");
  }
}
static void proj_rows(void) {
  add(R_TITLE, 0, "PROJECT", NULL);
  bool single = !strcmp(proj_mode, "none");
  for (int i = 0; i < 4; i++) {
    Row *r = add(R_ITEM, 1 + i, PROJ[i][1], NULL);
    r->on = single ? i == 0 : !strcmp(proj_mode, PROJ[i][0]);
    r->off = single || !proj_mode[0];
  }
  if (single) add(R_TEXT, 0, "Only one screen is connected", NULL);
  add(R_LINK, 10, "Display settings", NULL);
}
static void proj_got(const char *out, int status, void *data) {
  snprintf(proj_mode, sizeof proj_mode, "%.*s", (int)strcspn(out ? out : "", "\n"), out ? out : "");
  rebuild();
}
static void proj_query(void) {
  char *p = path_join(G.cfg, "project");
  const char *v[] = {p, "get", NULL};
  proj_mode[0] = 0;
  capture(v, proj_got, NULL);
  free(p);
}
static void proj_act(Row *r, int part) {
  if (r->id == 10) { pane_close(); open_settings("Display"); return; }
  if (r->off || r->id < 1 || r->id > 4 || !strcmp(proj_mode, "none")) return;
  char *p = path_join(G.cfg, "project");
  const char *v[] = {p, PROJ[r->id - 1][0], NULL};
  spawn(v, -1);
  free(p);
  pane_close();
}
static void cal_month(int *y, int *m) { /* el mes que se ve */
  time_t t = time(NULL);
  struct tm tm;
  localtime_r(&t, &tm);
  int k = tm.tm_year * 12 + tm.tm_mon + P.cal;
  *y = k / 12 + 1900; *m = k % 12;
}
static int first_wday(void) { /* el primer dia de la semana segun el idioma (1 = domingo) */
  int d = 1;
#ifdef _NL_TIME_FIRST_WEEKDAY
  d = *nl_langinfo(_NL_TIME_FIRST_WEEKDAY);
#endif
  return d >= 1 && d <= 7 ? d - 1 : 0;
}
static void cal_paint(Ctx *c, int y) {
  int yy, mm;
  cal_month(&yy, &mm);
  struct tm tm = {.tm_year = yy - 1900, .tm_mon = mm, .tm_mday = 1, .tm_hour = 12};
  mktime(&tm);
  char s[64];
  strftime(s, sizeof s, "%B %Y", &tm);
  bool hot = P.hover >= 0 && P.r[P.hover].k == R_CAL;
  text_draw(c, F_NORMAL, 24, y, CAL_HEAD, PW - 140, hot && P.hpart == 3 ? C_ACCENT_HI : C_FG, s);
  for (int b = 0; b < 2; b++) { /* flechas: mes anterior (arriba) y siguiente (abajo) */
    int bx = PW - PAD - 96 + b * 48;
    if (hot && P.hpart == b + 1) fill(c, bx, y + 4, 48, CAL_HEAD - 8, C_HOVER);
    for (int k = 0; k < 8; k++) {
      int ry = y + CAL_HEAD / 2 + (b ? k - 4 : 4 - k);
      fill(c, bx + 16 + k, ry, 2, 1, C_FG);
      fill(c, bx + 30 - k, ry, 2, 1, C_FG);
    }
  }
  int fw = first_wday(), cw = CAL_CW, x0 = PAD + (PW - 2 * PAD - 7 * cw) / 2;
  y += CAL_HEAD;
  for (int i = 0; i < 7; i++) {
    struct tm w = {.tm_wday = (fw + i) % 7};
    char a[16];
    strftime(a, sizeof a, "%a", &w);
    char *end = a;
    for (int j = 0; j < 2 && *end; j++) {
      end++;
      while ((*end & 0xc0) == 0x80) end++;
    }
    *end = 0;
    text_draw(c, F_NORMAL, x0 + i * cw + (cw - text_width(c, F_NORMAL, a)) / 2, y, CAL_WD, 0, C_FG, a);
  }
  y += CAL_WD;
  time_t now = time(NULL);
  struct tm today;
  localtime_r(&now, &today);
  static const int DM[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (yy % 4 == 0 && yy % 100) || yy % 400 == 0;
  int pm = (mm + 11) % 12, ppy = mm ? yy : yy - 1;
  bool pleap = (ppy % 4 == 0 && ppy % 100) || ppy % 400 == 0;
  int days = DM[mm] + (mm == 1 && leap), pdays = DM[pm] + (pm == 1 && pleap);
  int lead = (tm.tm_wday - fw + 7) % 7;
  bool this_month = today.tm_year == yy - 1900 && today.tm_mon == mm;
  for (int k = 0; k < 42; k++) {
    int day = k - lead + 1, cx = x0 + k % 7 * cw, cy = y + k / 7 * CAL_CELL;
    bool in = day >= 1 && day <= days, is_today = in && this_month && day == today.tm_mday;
    bool selected = P.selected_date ? P.selected_date == (yy * 12 + mm) * 100 + day && in : is_today;
    if (selected || (hot && P.hpart == k + 10)) {
      fill(c, cx + 1, cy + 1, cw - 2, CAL_CELL - 2, selected ? C_ACCENT_HI : 0xff888888);
      fill(c, cx + 3, cy + 3, cw - 6, CAL_CELL - 6, C_BTN);
    }
    if (is_today) fill(c, cx + 4, cy + 4, cw - 8, CAL_CELL - 8, C_ACCENT);
    char n[4];
    snprintf(n, sizeof n, "%d", day < 1 ? pdays + day : day > days ? day - days : day);
    text_draw(c, F_NORMAL, cx + (cw - text_width(c, F_NORMAL, n)) / 2, cy, CAL_CELL, 0, in ? C_FG : C_DIM, n);
  }
}
static int cal_part(int x, int y) { /* 1 anterior, 2 siguiente, 3 el titulo (vuelve a hoy) */
  if (y < CAL_HEAD) {
    if (x >= PW - PAD - 96 && x < PW - PAD) return 1 + (x - (PW - PAD - 96)) / 48;
    return x < PW / 2 ? 3 : 0;
  }
  y -= CAL_HEAD + CAL_WD;
  if (y < 0 || y >= 6 * CAL_CELL || x < PAD || x >= PW - PAD) return 0;
  return 10 + y / CAL_CELL * 7 + (x - PAD) / CAL_CW;
}
static void cal_act(Row *r, int part) {
  if (r->id == 3) { pane_close(); open_settings("Date & time"); return; }
  if (r->id == 1 || part == 3) P.cal = P.selected_date = 0;
  else if (part >= 10) {
    int yy, mm;
    cal_month(&yy, &mm);
    struct tm tm = {.tm_year = yy - 1900, .tm_mon = mm, .tm_mday = 1, .tm_hour = 12, .tm_isdst = -1};
    mktime(&tm);
    tm.tm_mday += part - 10 - (tm.tm_wday - first_wday() + 7) % 7;
    tm.tm_isdst = -1;
    mktime(&tm);
    int month = (tm.tm_year + 1900) * 12 + tm.tm_mon;
    P.cal += month - (yy * 12 + mm);
    P.selected_date = month * 100 + tm.tm_mday;
  } else if (part) P.cal += part == 1 ? -1 : 1;
  surf_dirty(&P.surf);
}
void pane_tick(void) { if (P.open && P.kind == PANE_CAL) rebuild(); }

/* Centro de actividades: avisos y No molestar, de alto completo como Windows 10 */
static void notif_rows(void) {
  Row *title = add(R_TITLE, 2, "Notifications", NULL);
  add(R_TOGGLE, 1, "Do not disturb", NULL)->on = dnd_on();
  add(R_SEP, 0, NULL, NULL);
  NoteView v[20];
  int n = notify_history(v, 20), shown = 0;
  long mark = notif_mark(), top = mark;
  for (int i = 0; i < n; i++) {
    if ((long)v[i].id <= mark) continue;
    top = MAX(top, (long)v[i].id);
    const char *app = v[i].app && strcmp(v[i].app, "notify-send") ? v[i].app : "";
    char sub[160];
    snprintf(sub, sizeof sub, "%s%s%s", app, *app && v[i].body && *v[i].body ? " · " : "", v[i].body ? v[i].body : "");
    for (char *c = sub; *c; c++) if (*c == '\n') *c = ' ';
    Row *r = add(R_ITEM, 100 + i, v[i].summary, sub); /* sin icono: el Centro de actividades va solo con texto */
    snprintf(r->data, sizeof r->data, "%s", v[i].icon && v[i].icon[0] == '/' ? v[i].icon : v[i].entry ? v[i].entry : "");
    r->busy = v[i].icon && v[i].icon[0] == '/'; /* data es un archivo, no una app */
    shown++;
  }
  if (!shown) add(R_TEXT, 0, "No new notifications", NULL);
  else { snprintf(title->sub, sizeof title->sub, "Clear all"); title->val = (int)top; }
}
static void notif_act(Row *r, int part) {
  if (r->id == 1) {
    char *p = rt_file("labwc-dnd");
    if (dnd_on()) unlink(p);
    else { int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) close(fd); }
    free(p);
    rebuild();
  } else if (r->id == 2) {
    if (!part || !r->sub[0]) return;
    char *p = rt_file("labwc-notif-cleared");
    FILE *f = fopen(p, "we");
    if (f) { fprintf(f, "%d", r->val); fclose(f); }
    free(p);
    rebuild();
  } else if (r->id >= 100 && r->data[0]) {
    if (r->busy) { const char *a[] = {"xdg-open", r->data, NULL}; run(a); }
    else { const char *a[] = {"gtk-launch", r->data, NULL}; run(a); }
    pane_close();
  }
}

/* ================= sonido ================= */
typedef struct { char name[128], desc[96], port[64]; int vol; bool mute; } Dev;
static int pactl_list(const char *text, Dev *d, int max) {
  char *out = strdup(text);
  int n = -1;
  for (char *l = out ? strtok(out, "\n") : NULL; l; l = strtok(NULL, "\n")) {
    while (*l == ' ' || *l == '\t') l++;
    if (!strncmp(l, "Sink #", 6) || !strncmp(l, "Source #", 8)) {
      if (n + 1 >= max) break;
      memset(&d[++n], 0, sizeof d[n]);
    } else if (n >= 0 && !strncmp(l, "Name: ", 6)) snprintf(d[n].name, sizeof d[n].name, "%s", l + 6);
    else if (n >= 0 && !strncmp(l, "Description: ", 13)) snprintf(d[n].desc, sizeof d[n].desc, "%s", l + 13);
    else if (n >= 0 && !strncmp(l, "Active Port: ", 13)) snprintf(d[n].port, sizeof d[n].port, "%s", l + 13);
    else if (n >= 0 && !strncmp(l, "Mute: ", 6)) d[n].mute = !strncmp(l + 6, "yes", 3);
    else if (n >= 0 && !strncmp(l, "Volume: ", 8) && !d[n].vol) {
      char *pc = strchr(l, '%');
      if (pc) { char *s = pc; while (s > l && s[-1] >= '0' && s[-1] <= '9') s--; d[n].vol = atoi(s); }
    }
  }
  free(out);
  return n + 1;
}
static char *pactl_default(const char *info, const char *key) {
  const char *p = strstr(info, key);
  if (!p) return NULL;
  p += strlen(key);
  return strndup(p, strcspn(p, "\n"));
}
/* Salidas fisicas de las tarjetas. Una tele por HDMI no aparece como "sink" hasta cambiar el perfil
 * de la tarjeta, asi que las que no estan en el perfil activo se ofrecen aparte (como en Windows). */
typedef struct { char card[96], port[64], label[64], tv[64], profile[96]; int prio; bool usable, active; } Out;
static Out *outs; /* 24, se piden al leer las tarjetas y se sueltan al cerrar */
static int nouts;
/* audifonos Bluetooth: a veces quedan con el perfil apagado (sin salida) y no salian en la lista */
typedef struct { char addr[24], desc[64]; } BtOut;
static BtOut bts[8];
static int nbts;
/* deja el audifono con audio de alta calidad (A2DP) y como salida predeterminada; $1 = direccion con "_" */
#define BT_AUDIO_SH \
  "c=bluez_card.$1; i=0\n" \
  "while ! pactl list short cards | grep -qF \"$c\"; do i=$((i+1)); [ $i -gt 50 ] && exit 2; sleep .2; done\n" \
  "info=$(LC_ALL=C pactl list cards | awk -v c=\"$c\" '/^Card #/{f=0} $0==\"\\tName: \"c{f=1} f')\n" \
  "case $(printf '%s\\n' \"$info\" | sed -n 's/^\\tActive Profile: //p') in a2dp-sink*|headset-head-unit*) ;; *)\n" \
  "  p=$(printf '%s\\n' \"$info\" | awk '/^\\t\\ta2dp-sink[^:]*: / && !/available: no/{sub(/^\\t\\t/,\"\");sub(/: .*/,\"\");print;exit}')\n" \
  "  [ -z \"$p\" ] && p=$(printf '%s\\n' \"$info\" | awk '/^\\t\\theadset-head-unit[^:]*: / && !/available: no/{sub(/^\\t\\t/,\"\");sub(/: .*/,\"\");print;exit}')\n" \
  "  [ -n \"$p\" ] && pactl set-card-profile \"$c\" \"$p\" ;; esac\n" \
  "i=0; while :; do s=$(pactl list short sinks | awk -v a=\"bluez_output.$1\" 'index($2,a)==1{print $2;exit}')\n" \
  "  [ -n \"$s\" ] && break; i=$((i+1)); [ $i -gt 30 ] && exit 2; sleep .2; done\n" \
  "pactl set-default-sink \"$s\" && echo ok" /* capture() no da el codigo de salida: se avisa por la salida */
void bt_audio_use(const char *addr, CaptureFn done) {
  const char *a[] = {"sh", "-c", BT_AUDIO_SH, "sh", addr, NULL};
  capture(a, done, NULL);
}
static void read_cards(const char *text) {
  char *out = strdup(text), *sv = NULL, card[96] = "", active[96] = "";
  struct { char name[96]; int prio; bool ok; } pr[48];
  int npr = 0, sec = 0; /* 1 perfiles, 2 puertos */
  Out *o = NULL;
  nouts = nbts = 0;
  if (!outs && !(outs = calloc(24, sizeof *outs))) { free(out); return; }
  for (char *l = out ? strtok_r(out, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
    int tabs = strspn(l, "\t");
    l += tabs;
    if (!strncmp(l, "Card #", 6)) { card[0] = active[0] = 0; npr = sec = 0; o = NULL; continue; }
    if (tabs == 1) {
      if (!strncmp(l, "Name: ", 6)) snprintf(card, sizeof card, "%s", l + 6);
      sec = !strncmp(l, "Profiles:", 9) ? 1 : !strncmp(l, "Ports:", 6) ? 2 : 0;
      if (!strncmp(l, "Active Profile: ", 16)) snprintf(active, sizeof active, "%s", l + 16);
      o = NULL;
    } else if (sec == 0 && tabs == 2 && !strncmp(card, "bluez_card.", 11) && !strncmp(l, "device.description = \"", 22) && nbts < 8) {
      BtOut *b = &bts[nbts++];
      snprintf(b->addr, sizeof b->addr, "%s", card + 11);
      snprintf(b->desc, sizeof b->desc, "%.*s", (int)strcspn(l + 22, "\""), l + 22);
    } else if (sec == 1 && tabs == 2 && npr < 48) {
      char *e = strstr(l, ": "), *p = strstr(l, "priority: ");
      if (!e || !p) continue;
      snprintf(pr[npr].name, sizeof pr[npr].name, "%.*s", (int)(e - l), l);
      pr[npr].prio = atoi(p + 10);
      pr[npr++].ok = !strstr(p, "available: no");
    } else if (sec == 2 && tabs == 2) {
      o = NULL;
      char *e = strstr(l, ": "), *p = e ? strstr(e, " (type: ") : NULL;
      /* solo salidas de tarjetas ALSA; las de Bluetooth ya salen como dispositivos */
      if (!p || nouts >= 24 || strncmp(card, "alsa_card.", 10) || strstr(l, "input")) continue;
      o = &outs[nouts++];
      memset(o, 0, sizeof *o);
      snprintf(o->card, sizeof o->card, "%s", card);
      snprintf(o->port, sizeof o->port, "%.*s", (int)(e - l), l);
      snprintf(o->label, sizeof o->label, "%.*s", (int)(p - e - 2), e + 2);
      o->usable = !strstr(p, ", not available");
    } else if (o && !strncmp(l, "device.product.name = \"", 23)) {
      snprintf(o->tv, sizeof o->tv, "%.*s", (int)strcspn(l + 23, "\""), l + 23);
    } else if (o && !strncmp(l, "Part of profile(s): ", 20)) {
      char *s2 = NULL;
      for (char *t = strtok_r(l + 20, ",", &s2); t; t = strtok_r(NULL, ",", &s2)) {
        while (*t == ' ') t++;
        if (!strcmp(t, active)) o->active = true;
        for (int i = 0; i < npr; i++)
          if (pr[i].ok && pr[i].prio > o->prio && !strncmp(t, "output:", 7) && !strcmp(t, pr[i].name)) {
            o->prio = pr[i].prio;
            snprintf(o->profile, sizeof o->profile, "%s", t);
          }
      }
      o = NULL;
    }
  }
  free(out);
}
/* la tele o monitor conectado al puerto que usa este dispositivo */
static const char *tv_of(const Dev *d) {
  for (int i = 0; i < nouts; i++)
    if (outs[i].tv[0] && outs[i].active && !strcmp(outs[i].port, d->port) && strstr(d->name, outs[i].card + 10)) return outs[i].tv;
  return NULL;
}
/* cambia el perfil de la tarjeta y deja esa salida como predeterminada */
/* Requests are independent. Drop late replies after closing or changing devices. */
static uintptr_t audio_epoch;
static char *audio_data[4];
static int audio_level[3];
static void audio_clear(void) {
  audio_epoch += 4;
  audio_level[1] = audio_level[2] = -1;
  for (int i = 0; i < 4; i++) { free(audio_data[i]); audio_data[i] = NULL; }
}
static void audio_reply(const char *out, int st, void *token) {
  uintptr_t id = (uintptr_t)token;
  if (id / 4 != audio_epoch / 4 || !P.open || P.kind != PANE_VOL) return;
  free(audio_data[id % 4]);
  audio_data[id % 4] = strdup(out);
  if (audio_data[0] && audio_data[1] && audio_data[2]) rebuild();
}
static void audio_request(int i) {
  const char *types[] = {NULL, "sinks", "sources", "cards"};
  const char *v[] = {"env", "LC_ALL=C", "pactl", i ? "list" : "info", types[i], NULL};
  capture(v, audio_reply, (void *)(audio_epoch + i));
}
static void audio_refresh(void) {
  audio_clear();
  for (int i = 0; i < 3; i++) audio_request(i);
}
static void audio_changed(const char *out, int st, void *data) {
  bar_refresh_volume();
  if (P.open && P.kind == PANE_VOL) { audio_refresh(); rebuild(); }
}
static void use_output(const Out *o) {
  char sink[256], part[96];
  snprintf(part, sizeof part, "%.*s", (int)strcspn(o->profile + 7, "+"), o->profile + 7);
  snprintf(sink, sizeof sink, "alsa_output.%s.%s", o->card + 10, part);
  const char *a[] = {"sh", "-c",
                     "pactl set-card-profile \"$1\" \"$2\" || exit 1\n"
                     "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do\n"
                     " pactl list short sinks | grep -qF \"$3\" && break; sleep 0.1; done\n"
                     "pactl set-default-sink \"$3\" && pactl set-sink-port \"$3\" \"$4\"",
                     "sh", o->card, o->profile, sink, o->port, NULL};
  capture(a, audio_changed, NULL);
}
/* como Windows 10: el dispositivo arriba (clic: despliega la lista de salidas) y un solo deslizador */
static void sound_rows(void) {
  Dev d[16];
  if (!audio_data[0] || !audio_data[1] || !audio_data[2]) {
    add(R_TEXT, 0, "Loading audio devices…", NULL);
    return;
  }
  int n = pactl_list(audio_data[1], d, 16);
  char *def = pactl_default(audio_data[0], "Default Sink: ");
  /* "pactl list cards" es lo mas pesado: solo con la lista abierta o si el sonido va por HDMI (nombre de la tele) */
  nouts = nbts = 0;
  if (P.expand || (def && strstr(def, "hdmi"))) {
    if (!audio_data[3]) {
      audio_data[3] = strdup("");
      audio_request(3);
    } else read_cards(audio_data[3]);
  }
  int di = -1;
  for (int i = 0; i < n; i++) if (def && !strcmp(d[i].name, def)) di = i;
  free(def);
  const char *tv = di >= 0 ? tv_of(&d[di]) : NULL;
  Row *h = add(R_HEAD, 4, di < 0 ? "No output device" : tv ? tv : d[di].desc[0] ? d[di].desc : d[di].name, NULL);
  h->on = P.expand;
  if (P.expand) {
    int shown = 0;
    for (int i = 0; i < n; i++) {
      const char *t = tv_of(&d[i]);
      Row *r = add(R_CHOICE, 200 + i, t ? t : d[i].desc[0] ? d[i].desc : d[i].name, t ? d[i].desc : NULL);
      r->on = i == di;
      snprintf(r->data, sizeof r->data, "%s", d[i].name);
      shown++;
    }
    for (int i = 0; i < nouts; i++) {
      Out *o = &outs[i];
      if (o->active || !o->usable || !o->profile[0]) continue;
      add(R_CHOICE, 400 + i, o->tv[0] ? o->tv : o->label, o->tv[0] ? o->label : "Click to use this output");
      shown++;
    }
    for (int i = 0; i < nbts; i++) { /* audifono conectado sin salida de audio: se ofrece igual */
      bool has = false;
      for (int k = 0; k < n; k++) if (!strncmp(d[k].name, "bluez_output.", 13) && strstr(d[k].name, bts[i].addr)) has = true;
      if (has) continue;
      add(R_CHOICE, 500 + i, bts[i].desc, "Bluetooth · click to use");
      shown++;
    }
    if (!shown) add(R_TEXT, 0, "No devices", NULL);
    add(R_SEP, 0, NULL, NULL);
  }
  Row *s = add(R_SLIDER, 1, NULL, NULL);
  s->val = di >= 0 ? d[di].vol : 0;
  s->muted = di >= 0 && d[di].mute;
  if (audio_level[1] >= 0) { s->val = audio_level[1]; s->muted = false; }
  snprintf(s->icon, sizeof s->icon, "%s", s->muted ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic");
  /* microfono: igual, su dispositivo arriba (clic: lista) y su deslizador */
  n = pactl_list(audio_data[2], d, 16);
  def = pactl_default(audio_data[0], "Default Source: ");
  di = -1;
  for (int i = 0; i < n; i++) if (def && !strcmp(d[i].name, def)) di = i;
  free(def);
  bool mon = di >= 0 && strlen(d[di].name) > 8 && !strcmp(d[di].name + strlen(d[di].name) - 8, ".monitor");
  add(R_SEP, 0, NULL, NULL);
  Row *hm = add(R_HEAD, 5, di < 0 || mon ? "No microphone" : d[di].desc[0] ? d[di].desc : d[di].name, NULL);
  hm->on = P.expand_in;
  if (P.expand_in) {
    int shown = 0;
    for (int i = 0; i < n; i++) {
      size_t L = strlen(d[i].name);
      if (L > 8 && !strcmp(d[i].name + L - 8, ".monitor")) continue; /* no son microfonos */
      Row *r = add(R_CHOICE, 300 + i, d[i].desc[0] ? d[i].desc : d[i].name, NULL);
      r->on = i == di;
      snprintf(r->data, sizeof r->data, "%s", d[i].name);
      shown++;
    }
    if (!shown) add(R_TEXT, 0, "No microphones", NULL);
    add(R_SEP, 0, NULL, NULL);
  }
  if (di >= 0 && !mon) {
    Row *m = add(R_SLIDER, 2, NULL, NULL);
    m->val = d[di].vol;
    m->muted = d[di].mute;
    if (audio_level[2] >= 0) { m->val = audio_level[2]; m->muted = false; }
    snprintf(m->icon, sizeof m->icon, "%s", m->muted ? "microphone-sensitivity-muted-symbolic" : "audio-input-microphone-symbolic");
  }
  if (P.status[0]) add(R_TEXT, 0, P.status, NULL);
  add(R_LINK, 3, "Volume mixer", NULL);
}
/* arrastrar manda muchos valores: solo un pactl a la vez y al final siempre el ultimo */
static int vol_want[3] = {-1, -1, -1};
static bool vol_unmute[3];
static bool vol_busy[3];
static void vol_send(int id);
static void vol_sent(int st, void *u) {
  int id = (int)(intptr_t)u;
  vol_busy[id] = false;
  if (vol_want[id] >= 0) vol_send(id);
  else bar_refresh_volume();
}
static void vol_send(int id) {
  char pct[16];
  snprintf(pct, sizeof pct, "%d%%", vol_want[id]);
  vol_want[id] = -1;
  /* un solo pactl por paso; el silencio se quita aparte y solo si estaba puesto */
  if (vol_unmute[id]) {
    vol_unmute[id] = false;
    const char *u[] = {"pactl", id == 1 ? "set-sink-mute" : "set-source-mute", id == 1 ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@", "0", NULL};
    spawn(u, -1);
  }
  const char *a[] = {"pactl", id == 1 ? "set-sink-volume" : "set-source-volume", id == 1 ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@", pct, NULL};
  pid_t p = spawn(a, -1);
  if (p <= 0) return;
  vol_busy[id] = true;
  wait_child(p, vol_sent, (void *)(intptr_t)id);
}
static void sound_set(int id, int v) {
  if (id == 1 || id == 2) audio_level[id] = v;
  vol_want[id] = v;
  if (!vol_busy[id]) vol_send(id);
}
static void mixer_closed(int st, void *u) {
  bar_refresh_volume();
  if (P.open && P.kind == PANE_VOL) { audio_refresh(); rebuild(); }
}
static void open_mixer(void) {
  const char *a[] = {"sh", "-c",
                     "for m in pavucontrol pavucontrol-qt pwvucontrol; do command -v $m >/dev/null && exec $m; done\n"
                     "exec notify-send 'Volume mixer' 'Install pavucontrol to use it'",
                     NULL};
  wait_child(spawn(a, -1), mixer_closed, NULL);
  pane_close();
}
static void bt_audio_done(const char *out, int st, void *u) {
  bar_refresh_volume();
  if (P.open && P.kind == PANE_VOL) { P.status[0] = 0; audio_refresh(); rebuild(); }
}
static void sound_act(Row *r, int part) {
  if ((r->id == 1 || r->id == 2) && part == 1) { /* icono: silenciar */
    const char *a[] = {"pactl", r->id == 1 ? "set-sink-mute" : "set-source-mute", r->id == 1 ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@", "toggle", NULL};
    capture(a, audio_changed, NULL);
  } else if (r->id == 3) {
    open_mixer();
  } else if (r->id == 4 || r->id == 5) {
    if (r->id == 4) P.expand = !P.expand;
    else P.expand_in = !P.expand_in;
    rebuild();
  } else if (r->id >= 500 && r->id - 500 < nbts) {
    P.expand = false;
    snprintf(P.status, sizeof P.status, "Connecting audio...");
    surf_dirty(&P.surf);
    bt_audio_use(bts[r->id - 500].addr, bt_audio_done);
  } else if (r->id >= 400 && r->id - 400 < nouts) {
    Out o = outs[r->id - 400];
    P.expand = false;
    use_output(&o);
  } else if (r->id >= 200 && r->id < 400 && r->data[0]) {
    P.expand = P.expand_in = false;
    const char *a[] = {"pactl", r->id < 300 ? "set-default-sink" : "set-default-source", r->data, NULL};
    capture(a, audio_changed, NULL);
  }
}

/* ================= Bluetooth (BlueZ por D-Bus) ================= */
static int bt_read(BtDev *dv, int max, bool *powered) {
  sd_bus_message *m = NULL;
  int n = 0;
  P.adapter[0] = 0;
  *powered = false;
  if (sd_bus_call_method(G.sys, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL, &m, "") < 0) return -1;
  if (sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}") < 0) { sd_bus_message_unref(m); return -1; }
  while (sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
    const char *path;
    sd_bus_message_read(m, "o", &path);
    BtDev cur = {0};
    bool is_dev = false;
    cur.battery = -1;
    snprintf(cur.path, sizeof cur.path, "%s", path);
    sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
      const char *iface;
      sd_bus_message_read(m, "s", &iface);
      int which = !strcmp(iface, "org.bluez.Adapter1") ? 1 : !strcmp(iface, "org.bluez.Device1") ? 2 : !strcmp(iface, "org.bluez.Battery1") ? 3 : 0;
      if (which == 1 && !P.adapter[0]) snprintf(P.adapter, sizeof P.adapter, "%s", path);
      if (which == 2) is_dev = true;
      sd_bus_message_enter_container(m, 'a', "{sv}");
      while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *k;
        sd_bus_message_read(m, "s", &k);
        const char *sig = NULL;
        sd_bus_message_peek_type(m, NULL, &sig);
        if (which == 1 && !strcmp(k, "Powered") && sig && !strcmp(sig, "b")) {
          int b; sd_bus_message_read(m, "v", "b", &b); *powered = b;
        } else if (which == 2 && (!strcmp(k, "Alias") || !strcmp(k, "Icon")) && sig && !strcmp(sig, "s")) {
          const char *s; sd_bus_message_read(m, "v", "s", &s);
          if (!strcmp(k, "Alias")) snprintf(cur.name, sizeof cur.name, "%s", s);
          else snprintf(cur.icon, sizeof cur.icon, "%s", s);
        } else if (which == 2 && (!strcmp(k, "Paired") || !strcmp(k, "Connected")) && sig && !strcmp(sig, "b")) {
          int b; sd_bus_message_read(m, "v", "b", &b);
          if (!strcmp(k, "Paired")) cur.paired = b; else cur.connected = b;
        } else if (which == 3 && !strcmp(k, "Percentage") && sig && !strcmp(sig, "y")) {
          uint8_t y; sd_bus_message_read(m, "v", "y", &y); cur.battery = y;
        } else sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
      }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
    if (is_dev && n < max && cur.name[0]) dv[n++] = cur;
    else if (!is_dev && cur.battery >= 0) /* Battery1 puede venir en el mismo objeto que Device1 */
      for (int i = 0; i < n; i++) if (!strcmp(dv[i].path, cur.path)) dv[i].battery = cur.battery;
  }
  sd_bus_message_unref(m);
  return n;
}
static bool bt_shown_on; /* para la altura: apagado o sin adaptador no hay lista que esperar */
static void bt_rows(void) {
  BtDev dv[24];
  bool on = false;
  int n = bt_read(dv, 24, &on);
  bt_shown_on = n >= 0 && P.adapter[0] && on;
  if (n < 0 || !P.adapter[0]) { add(R_TITLE, 0, "Bluetooth", NULL); add(R_TEXT, 0, "No Bluetooth adapter", NULL); return; }
  add(R_TOGGLE, 1, "Bluetooth", NULL)->on = on;
  if (P.status[0]) add(R_TEXT, 0, P.status, NULL);
  add(R_SEP, 0, NULL, NULL);
  if (!on) { add(R_TEXT, 0, "Bluetooth is off", NULL); add(R_LINK, 900, "Bluetooth settings", NULL); return; }
  /* conectados primero, luego emparejados, luego el resto */
  for (int pass = 0; pass < 3; pass++)
    for (int i = 0; i < n; i++) {
      int rank = dv[i].connected ? 0 : dv[i].paired ? 1 : 2;
      if (rank != pass) continue;
      if (rank == 2 && strlen(dv[i].name) == 17 && dv[i].name[2] == '-' && dv[i].name[5] == '-') continue; /* sin nombre */
      char sub[96];
      if (dv[i].connected && dv[i].battery >= 0) snprintf(sub, sizeof sub, "Connected · battery %d%%", dv[i].battery);
      else snprintf(sub, sizeof sub, "%s", dv[i].connected ? "Connected · click to disconnect" : dv[i].paired ? "Paired · click to connect" : "Click to pair");
      if (dv[i].connected && dv[i].paired && !P.bt_checked) bt_ensure(dv[i].path);
      Row *r = add(R_ITEM, 100 + i, dv[i].name, sub);
      r->on = dv[i].connected;
      r->trash = dv[i].paired;
      snprintf(r->icon, sizeof r->icon, "%s", dv[i].icon[0] ? dv[i].icon : "bluetooth-symbolic");
      snprintf(r->data, sizeof r->data, "%s", dv[i].path);
      r->val = dv[i].connected ? 2 : dv[i].paired ? 1 : 0;
    }
  add(R_BUTTON, 2, P.scan_timer ? "Searching..." : "Search for devices", NULL);
  P.bt_checked = true;
  add(R_LINK, 900, "Bluetooth settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
static int bt_done(sd_bus_message *m, void *u, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  say(err ? "Could not do it" : (const char *)u);
  return 0;
}
static char bt_path[128], bt_name[96];
/* el resultado tambien como aviso: el panel puede estar cerrado */
static void bt_tell(const char *title, const char *body) { notify_local("bluetooth", title, body); }
static int bt_tries;
static int bt_connected(sd_bus_message *m, void *u, sd_bus_error *e);
static int bt_retry(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  sd_bus_call_method_async(G.sys, NULL, "org.bluez", bt_path, "org.bluez.Device1", "Connect", bt_connected, u, "");
  return 0;
}
static int bt_connected(sd_bus_message *m, void *u, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (!err || sd_bus_error_has_name(err, "org.bluez.Error.AlreadyConnected")) {
    say("Connected");
    return 0;
  }
  /* recien emparejados (o recien sacados del estuche) muchos audifonos rechazan el primer intento: reintentar */
  const char *msg = err->message ? err->message : "";
  if (++bt_tries < 5 && (sd_bus_error_has_name(err, "org.bluez.Error.InProgress") || sd_bus_error_has_name(err, "org.bluez.Error.Failed") ||
                         strstr(msg, "busy") || strstr(msg, "socket") || strstr(msg, "refused") || strstr(msg, "page-timeout"))) {
    say("Connecting...");
    timer_after(4000, bt_retry, u);
    return 0;
  }
  /* llaves viejas (p. ej. se emparejo en otro sistema o se reinicio el audifono): olvidar y volver a emparejar */
  if (u && (strstr(err->message ? err->message : "", "key") || sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationFailed") ||
            sd_bus_error_has_name(err, "org.bluez.Error.AuthenticationRejected") || strstr(err->message ? err->message : "", "Permission"))) {
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "RemoveDevice", NULL, NULL, "o", (const char *)u);
    say("It needs pairing again: put it in pairing mode and click Search");
    bt_tell(bt_name, "It needs pairing again: put it in pairing mode, open Bluetooth and click Search");
  } else { say("Couldn't connect. Is it turned on and nearby?"); bt_tell(bt_name, "Couldn't connect. Is it turned on, out of its case and nearby?"); }
  return 0;
}
static int bt_paired(sd_bus_message *m, void *u, sd_bus_error *e) {
  /* lo que sigue (confianza, conectar el audio, cambiar la salida, aviso) lo hace screens.c al ver el cambio en BlueZ */
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (err && !sd_bus_error_has_name(err, "org.bluez.Error.AlreadyExists") && !sd_bus_error_has_name(err, "org.bluez.Error.InProgress")) {
    say("Couldn't pair. Put it in pairing mode (usually hold its button) and try again");
    bt_tell(bt_name, "Couldn't pair. Put it in pairing mode (usually hold its button) and try again");
    return 0;
  }
  say("Paired. Connecting...");
  bt_ensure(bt_path);
  return 0;
}
static int bt_scan_tick(sd_event_source *s, uint64_t t, void *u) {
  if (++P.scan_ticks >= 15 || !P.open || P.kind != PANE_BT) {
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StopDiscovery", NULL, NULL, "");
    sd_event_source_unref(P.scan_timer);
    P.scan_timer = NULL;
    if (P.open && P.kind == PANE_BT) rebuild();
    return 0;
  }
  if (P.open && P.kind == PANE_BT) rebuild();
  uint64_t now;
  sd_event_now(G.ev, CLOCK_MONOTONIC, &now);
  sd_event_source_set_time(s, now + 2000000);
  sd_event_source_set_enabled(s, SD_EVENT_ON);
  return 0;
}
static void bt_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Bluetooth"); return; }
  if (r->id == 1) {
    if (!r->on) { const char *a[] = {"rfkill", "unblock", "bluetooth", NULL}; char *o = run_out(a); free(o); }
    sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Powered", NULL, "b", (int)!r->on);
    rebuild();
  } else if (r->id == 2 && !P.scan_timer && P.adapter[0]) {
    sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Pairable", NULL, "b", 1);
    sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StartDiscovery", NULL, NULL, "");
    P.scan_ticks = 0;
    P.scan_timer = timer_after(2000, bt_scan_tick, NULL);
    rebuild();
  } else if (r->id >= 100) {
    if (part == 1 && r->trash) {
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "RemoveDevice", bt_done, "Forgotten", "o", r->data);
      say("Forgetting...");
    } else if (r->val == 2) {
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", r->data, "org.bluez.Device1", "Disconnect", bt_done, "Disconnected", "");
      say("Disconnecting...");
    } else if (r->val == 1) {
      snprintf(bt_path, sizeof bt_path, "%s", r->data);
      snprintf(bt_name, sizeof bt_name, "%s", r->text);
      bt_tries = 0;
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", r->data, "org.bluez.Device1", "Connect", bt_connected, bt_path, "");
      say("Connecting...");
    } else {
      /* la busqueda estorba al emparejar; y sin "Pairable" BlueZ no guarda las llaves y luego no reconecta */
      if (P.scan_timer) { sd_event_source_disable_unref(P.scan_timer); P.scan_timer = NULL; }
      sd_bus_call_method_async(G.sys, NULL, "org.bluez", P.adapter, "org.bluez.Adapter1", "StopDiscovery", NULL, NULL, "");
      sd_bus_set_property(G.sys, "org.bluez", P.adapter, "org.bluez.Adapter1", "Pairable", NULL, "b", 1);
      snprintf(bt_path, sizeof bt_path, "%s", r->data);
      snprintf(bt_name, sizeof bt_name, "%s", r->text);
      /* de confianza ANTES de emparejar: al terminar, el audifono abre el audio por su cuenta y BlueZ lo deja
       * pasar sin preguntar (en KDE es la notificacion "Trust this device"; si nadie contesta, el audio se traba) */
      sd_bus_set_property(G.sys, "org.bluez", r->data, "org.bluez.Device1", "Trusted", NULL, "b", 1);
      sd_bus_message *pm = NULL; /* emparejar puede tardar: hasta 40 s */
      if (sd_bus_message_new_method_call(G.sys, &pm, "org.bluez", r->data, "org.bluez.Device1", "Pair") >= 0) {
        sd_bus_call_async(G.sys, NULL, pm, bt_paired, NULL, 40000000);
        sd_bus_message_unref(pm);
      }
      say("Pairing...");
    }
  }
}

/* ================= Wi-Fi (NetworkManager por D-Bus: abrir el panel no lanza ningun proceso) ================= */
typedef struct { char ssid[96]; int signal; bool use, secured; } Net;
static bool wifi_on;
static char *wifi_known;    /* "nmcli connection show": solo al desplegar una red (para Olvidar / reconectar) */
static Net *wnets;          /* redes visibles, sin repetir, la conectada primero y luego por senal */
static int nwnets;
static uintptr_t wifi_epoch;
static bool wifi_ready, wifi_available, wifi_rescan;
static void wifi_scan(bool fresh);

static void wifi_listed(const char *out, int status, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  char *copy = strdup(out), *p = copy, *line;
  Net *next = calloc(40, sizeof *next);
  if (!next || !copy) { free(next); free(copy); return; }
  free(wnets);
  wnets = next;
  nwnets = 0;
  while ((line = strsep(&p, "\n"))) {
    /* SSID is last so even colons and backslashes in its name survive. */
    char *used = strsep(&line, ":"), *signal = strsep(&line, ":"), *security = strsep(&line, ":");
    if (!line || !*line || strlen(line) >= sizeof next->ssid) continue;
    const char *ssid = line;
    bool use = *used == '*';
    int strength = atoi(signal);
    int j;
    for (j = 0; j < nwnets && strcmp(wnets[j].ssid, ssid); j++);
    if (j == nwnets) { if (nwnets == 40) continue; snprintf(wnets[nwnets++].ssid, sizeof wnets->ssid, "%s", ssid); }
    if (use || strength > wnets[j].signal) wnets[j].signal = strength;
    wnets[j].use |= use;
    wnets[j].secured |= *security && strcmp(security, "--");
  }
  free(copy);
  for (int i = 0; i < nwnets; i++) /* en uso primero, luego por senal */
    for (int j = i + 1; j < nwnets; j++)
      if (wnets[j].use > wnets[i].use || (wnets[j].use == wnets[i].use && wnets[j].signal > wnets[i].signal)) { Net t = wnets[i]; wnets[i] = wnets[j]; wnets[j] = t; }
  rebuild();
  if (wifi_rescan) { wifi_rescan = false; wifi_scan(true); }
}
static void wifi_scan(bool fresh) {
  const char *v[] = {"env", "LC_ALL=C", "nmcli", "-t", "--escape", "no", "-f", "IN-USE,SIGNAL,SECURITY,SSID",
                     "device", "wifi", "list", "--rescan", fresh ? "yes" : "no", NULL};
  capture(v, wifi_listed, (void *)wifi_epoch);
}
static void wifi_saved(const char *out, int st, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  free(wifi_known);
  wifi_known = strdup(out);
  rebuild();
}
static bool is_known(const char *ssid) {
  char want[128];
  snprintf(want, sizeof want, "802-11-wireless:%s\n", ssid);
  return wifi_known && strstr(wifi_known, want);
}
static void wifi_state(const char *out, int st, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  wifi_ready = true;
  wifi_available = !strncmp(out,"enabled",7) || !strncmp(out,"disabled",8);
  wifi_on = !strncmp(out,"enabled",7);
  if (wifi_on) {
    const char *k[] = {"env", "LC_ALL=C", "nmcli", "--escape", "no", "-t", "-f", "TYPE,NAME", "connection", "show", NULL};
    capture(k, wifi_saved, token);
    wifi_scan(false);
  }
  rebuild();
}
static void wifi_query(bool fresh) {
  if (!P.open || P.kind != PANE_NET) return;
  wifi_epoch++;
  wifi_ready = false;
  wifi_rescan = fresh;
  const char *v[] = {"env", "LC_ALL=C", "nmcli", "-t", "radio", "wifi", NULL};
  capture(v, wifi_state, (void *)wifi_epoch);
}
static void wifi_rows(void) {
  if (!wifi_ready || !wifi_available) {
    add(R_TEXT, 0, wifi_ready ? "NetworkManager unavailable" : "Loading Wi-Fi…", NULL);
    add(R_LINK, 900, "Network & Internet settings", NULL);
    return;
  }
  add(R_TOGGLE, 1, "Wi-Fi", NULL)->on = wifi_on;
  if (P.status[0]) add(R_TEXT, 0, P.status, NULL);
  add(R_SEP, 0, NULL, NULL);
  if (!wifi_on) { add(R_TEXT, 0, "Wi-Fi is turned off", NULL); add(R_LINK, 900, "Network & Internet settings", NULL); return; }
  Net *nets = wnets;
  int n = nwnets;
  for (int i = 0; i < n; i++) {
    bool open_ = P.sel[0] && !strcmp(P.sel, nets[i].ssid), k = open_ && is_known(nets[i].ssid);
    const char *lvl = nets[i].signal > 75 ? "excellent" : nets[i].signal > 50 ? "good" : nets[i].signal > 25 ? "ok" : "weak";
    const char *sub = nets[i].use ? (nets[i].secured ? "Connected, secured" : "Connected") : nets[i].secured ? "Secured" : "Open";
    Row *r = add(R_ITEM, 100 + i, nets[i].ssid, sub);
    r->on = nets[i].use || open_;
    r->val = nets[i].use | k << 1 | nets[i].secured << 2;
    snprintf(r->icon, sizeof r->icon, "network-wireless-signal-%s-symbolic", lvl);
    snprintf(r->data, sizeof r->data, "%s", nets[i].ssid);
    if (!open_) continue;
    /* desplegada como en Windows 10: botones a la derecha, o la clave si hace falta */
    if (P.asking[0] && !strcmp(P.asking, nets[i].ssid)) {
      add(R_TEXT, 0, "Enter the network security key", NULL);
      Row *e = add(R_ENTRY, 3, NULL, NULL);
      snprintf(e->data, sizeof e->data, "%s", nets[i].ssid);
      continue;
    }
    Row *b = add(R_BTNS, 6, nets[i].use ? "Disconnect" : "Connect", k ? "Forget" : NULL);
    b->val = r->val;
    snprintf(b->data, sizeof b->data, "%s", nets[i].ssid);
  }
  if (!n) add(R_TEXT, 0, "No networks", NULL);
  add(R_LINK, 900, "Network & Internet settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
static void wifi_after(const char *out, int st, void *u) {
  if (!P.open || P.kind != PANE_NET) return;
  free(wifi_known); wifi_known = NULL; /* pudo cambiar (olvidar, conectar a una nueva) */
  wifi_query(false);
  after_cmd(out, st, u);
}
static void wifi_cmd_refresh(const char *const argv[], const char *busy, const char *ok) {
  say(busy);
  capture(argv, wifi_after, (void *)ok);
}
static void wifi_kb_off(void) { /* el teclado vuelve a la app (solo se toma para escribir la clave) */
  if (!P.kb) return;
  P.kb = false;
  if (P.bar && P.bar->ls) {
    zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    wl_surface_commit(P.bar->s);
  }
  kb_acquire(); /* Esc sigue cerrando el panel */
}
static void wifi_send(void) {
  if (!P.asking[0]) return;
  const char *a[] = {"nmcli", "device", "wifi", "connect", P.asking, "password", P.pw, NULL};
  wifi_cmd_refresh(a, "Connecting...", "Connected");
  P.asking[0] = 0;
  explicit_bzero(P.pw, sizeof P.pw);
  wifi_kb_off();
}
static void wifi_ask(const char *ssid) {
  snprintf(P.asking, sizeof P.asking, "%s", ssid);
  P.pw[0] = 0;
  P.show_pw = false;
  if (!P.kb && P.bar && P.bar->ls) { /* la barra toma el teclado solo mientras se escribe */
    zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(P.bar->s);
    kb_acquire();
    P.kb = true;
  }
  rebuild();
}
static void wifi_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Network"); return; }
  if (r->id == 1 && G.sys) { /* encender/apagar por D-Bus, sin nmcli */
    r->on = !r->on;
    surf_dirty(&P.surf);
    sd_bus_call_method_async(G.sys, NULL, NM, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "Set", wifi_set_done, NULL,
                             "ssv", NM, "WirelessEnabled", "b", (int)r->on);
  } else if (r->id == 3) {
    if (part == 1) wifi_send();
    else if (part == 2) { P.show_pw = !P.show_pw; rebuild(); }
  } else if (r->id == 6) {
    int f = r->val;
    if (part == 2) {
      const char *a[] = {"nmcli", "connection", "delete", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Forgetting...", "Network forgotten");
    } else if (f & 1) {
      const char *a[] = {"nmcli", "connection", "down", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Disconnecting...", "Disconnected");
    } else if (f & 2) {
      const char *a[] = {"nmcli", "connection", "up", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Connecting...", "Connected");
    } else if (f & 4) wifi_ask(r->data);
    else {
      const char *a[] = {"nmcli", "device", "wifi", "connect", r->data, NULL};
      wifi_cmd_refresh(a, "Connecting...", "Connected");
    }
  } else if (r->id >= 100) { /* clic en una red: se despliega (otro clic la pliega) */
    bool same = P.sel[0] && !strcmp(P.sel, r->data);
    snprintf(P.sel, sizeof P.sel, "%s", same ? "" : r->data);
    if (P.asking[0] && strcmp(P.asking, P.sel)) { P.asking[0] = 0; explicit_bzero(P.pw, sizeof P.pw); wifi_kb_off(); }
    rebuild();
  }
}
static void act(Row *r, int part);
static void slide_to(int i, int x);
static int slider_x0(Row *r);
static int slider_w(Row *r);
static bool can_focus(Row *r) {
  return !(r->k == R_TEXT || r->k == R_SEP || r->k == R_ENTRY || (r->k == R_TITLE && !r->sub[0]));
}
/* teclado como Windows: flechas/Tab recorren, Enter o espacio activan, izquierda/derecha mueven deslizadores */
static void pane_nav(uint32_t sym) {
  int n = P.n, i = P.hover;
  if (!n) return;
  if (sym == XKB_KEY_Down || sym == XKB_KEY_Tab || sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab) {
    int d = sym == XKB_KEY_Up || sym == XKB_KEY_ISO_Left_Tab || (sym == XKB_KEY_Tab && kb_shift()) ? -1 : 1;
    for (int k = 0; k < n; k++) {
      i = i < 0 ? (d > 0 ? 0 : n - 1) : (i + d + n) % n;
      if (can_focus(&P.r[i])) break;
    }
    P.hover = i;
    Row *r = &P.r[i];
    P.hpart = r->k == R_BTNS || r->k == R_TITLE ? 1 : 0;
    { /* que se vea */
      int y = r->y - P.scroll;
      if (y < 0) P.scroll = r->y;
      else if (y + r->h > body_view()) P.scroll = r->y + r->h - body_view();
    }
    surf_dirty(&P.surf);
    return;
  }
  if (i < 0 || i >= n) return;
  Row *r = &P.r[i];
  if (sym == XKB_KEY_Left || sym == XKB_KEY_Right) {
    int d = sym == XKB_KEY_Right ? 1 : -1;
    if (r->k == R_CAL) cal_act(r, d < 0 ? 1 : 2);
    else if (r->k == R_STEPS) { int v = CLAMP(r->val + d, 0, 2); if (v != r->val) { r->val = v; act(r, 0); } }
    else if (r->k == R_SLIDER) slide_to(i, slider_x0(r) + slider_w(r) * CLAMP(r->val + d * 5, 0, 100) / 100 + (d > 0));
    else if (r->k == R_BTNS && r->sub[0]) { P.hpart = d < 0 ? 2 : 1; surf_dirty(&P.surf); }
    return;
  }
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter || sym == XKB_KEY_space) {
    if (r->k == R_SLIDER) act(r, 1); /* Enter en el volumen: silenciar */
    else if (r->k != R_STEPS) act(r, r->k == R_BTNS || r->k == R_TITLE ? MAX(P.hpart, 1) : 0);
  }
}
void pane_key(uint32_t sym, const char *utf8) {
  if (!P.open) return;
  if (!P.asking[0]) { if (sym == XKB_KEY_Escape) pane_close(); else pane_nav(sym); return; }
  size_t n = strlen(P.pw);
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) { wifi_send(); return; }
  if (sym == XKB_KEY_Escape) { P.asking[0] = 0; explicit_bzero(P.pw, sizeof P.pw); wifi_kb_off(); rebuild(); return; }
  if (sym == XKB_KEY_BackSpace) {
    while (n > 0 && (P.pw[n - 1] & 0xc0) == 0x80) n--; /* borrar el caracter completo */
    if (n > 0) n--;
    P.pw[n] = 0;
  } else if (utf8 && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < sizeof P.pw - 1) {
    strcat(P.pw, utf8);
  } else return;
  surf_dirty(&P.surf);
}

/* ================= dibujo ================= */
static void draw_switch(Ctx *c, int x, int y, bool on) {
  if (on) {
    fill_round(c, x, y, 38, 20, 10, C_ACCENT);
    fill_round(c, x + 23, y + 5, 10, 10, 5, C_WHITE);
  } else {
    fill_round(c, x, y, 38, 20, 10, 0xffcccccc);  /* apagado: contorno claro, como Windows 10 */
    fill_round(c, x + 2, y + 2, 34, 16, 8, C_BG);
    fill_round(c, x + 5, y + 5, 10, 10, 5, 0xffcccccc);
  }
}
static int slider_x0(Row *r) { return PAD + (r->icon[0] ? 30 : 2); }
static int slider_w(Row *r) { return PW - PAD - VAL_W - 4 - slider_x0(r); }

static void pane_paint(Surf *f, Ctx *c) {
  /* mismo color que la barra; borde fino solo en los lados que no tocan la barra */
  fill(c, 0, 0, f->w, f->h, P.kind == PANE_CAL ? C_BTN : C_BG);
  frame(c, 0, S.bar_top ? -1 : 0, f->w, f->h + 1, C_BORDER);
  for (int i = 0; i < P.n; i++) {
    Row *r = &P.r[i];
    int y = row_y(i), h = r->h, w = f->w - 2 * PAD;
    if (y + h < 0 || y > f->h) continue;
    bool hot = i == P.hover;
    switch (r->k) {
    case R_TITLE: {
      if (P.kind == PANE_PROJ) { text_px(c, 23, true, 24, y, h, C_WHITE, r->text); break; }
      int tx = PAD;
      if (P.kind == PANE_BAT && r->icon[0]) { /* porcentaje grande, como en Windows 10 */
        draw_icon(c, r->icon, PAD, y + 4, 40);
        text_px(c, 30, true, PAD + 50, y, h, C_WHITE, r->text);
        break;
      }
      if (r->icon[0]) { draw_icon(c, r->icon, PAD, y + (h - 20) / 2, 20); tx += 28; }
      if (P.kind == PANE_CAL && i == 0)
        cal_clock(c, y);
      else
        text_draw(c, F_BOLD, tx, y, h, w - (tx - PAD) - 70, C_FG, r->text);
      if (r->sub[0]) { /* enlace a la derecha ("Clear all") */
        int lw = text_width(c, F_NORMAL, r->sub);
        text_draw(c, F_NORMAL, PW - PAD - lw, y, h, lw, hot ? C_FG : C_ACCENT_HI, r->sub);
      }
      break;
    }
    case R_LINK: {
      int left = P.kind == PANE_CAL || P.kind == PANE_LANG || P.kind == PANE_PROJ ? 24 : PAD;
      text_draw(c, F_NORMAL, left, y, h, PW - 2 * left, hot ? C_FG : C_ACCENT_HI, r->text);
      break;
    }
    case R_HEAD: { /* dispositivo de sonido: clic despliega la lista, con flecha como en Windows 10 */
      if (hot) fill(c, PAD - 6, y + 2, w + 12, h - 4, C_HOVER);
      text_draw(c, F_NORMAL, PAD, y, h, w - 24, C_FG, r->text);
      for (int k = 0; k < 5; k++) { /* flecha de 9 px: hacia arriba desplegado, hacia abajo plegado */
        int yy = y + h / 2 + (r->on ? 2 - k : k - 2);
        fill(c, PW - PAD - 10 + k, yy, 1, 1, C_FG);
        fill(c, PW - PAD - 2 - k, yy, 1, 1, C_FG);
      }
      break;
    }
    case R_BTNS: { /* botones a la derecha: el principal con color */
      int bw = MAX(96, text_width(c, F_NORMAL, r->text) + 28), bx = PW - PAD - bw;
      fill(c, bx, y + 4, bw, h - 8, P.hover == i && P.hpart == 1 ? C_ACCENT_HI : C_ACCENT);
      text_draw(c, F_NORMAL, bx + (bw - text_width(c, F_NORMAL, r->text)) / 2, y + 4, h - 8, bw, C_WHITE, r->text);
      if (r->sub[0]) {
        int sw = MAX(96, text_width(c, F_NORMAL, r->sub) + 28), sx = bx - 8 - sw;
        fill(c, sx, y + 4, sw, h - 8, P.hover == i && P.hpart == 2 ? C_BTN_LINE : C_BTN);
        text_draw(c, F_NORMAL, sx + (sw - text_width(c, F_NORMAL, r->sub)) / 2, y + 4, h - 8, sw, C_FG, r->sub);
      }
      break;
    }
    case R_STEPS: { /* modo de energia: 3 paradas, como el deslizador de Windows 10 */
      int x0 = PAD + 6, sw = PW - 2 * PAD - 12, cy = y + 14, fx = x0 + sw * r->val / 2;
      fill(c, x0, cy - 1, sw, 2, 0xff999999);
      fill(c, x0, cy - 1, fx - x0, 2, C_ACCENT);
      for (int k = 0; k < 3; k++) fill(c, x0 + sw * k / 2 - (k == 2), cy + 6, 1, 5, 0xff999999);
      fill_round(c, fx - 4, cy - 12, 8, 24, 4, i == P.drag ? C_WHITE : C_ACCENT);
      text_draw(c, F_NORMAL, PAD, y + 28, 20, w / 2, C_DIM, "Best battery life");
      int lw = text_width(c, F_NORMAL, "Best performance");
      text_draw(c, F_NORMAL, PW - PAD - lw, y + 28, 20, lw, C_DIM, "Best performance");
      break;
    }
    case R_TEXT: text_draw(c, F_NORMAL, PAD, y, h, w, C_DIM, r->text); break;
    case R_CAL: cal_paint(c, y); break;
    case R_SEP:
      if (P.kind == PANE_CAL) fill(c, 1, y + h / 2, PW - 2, 1, 0xff515151);
      else fill(c, PAD, y + h / 2, w, 1, C_BORDER);
      break;
    case R_TOGGLE:
      if (hot) fill_round(c, PAD - 6, y + 2, w + 12, h - 4, 0, C_HOVER);
      text_draw(c, F_BOLD, PAD, y, h, w - 50, C_FG, r->text);
      draw_switch(c, PW - PAD - 38, y + (h - 20) / 2, r->on);
      break;
    case R_SLIDER: {
      int x0 = slider_x0(r), sw = slider_w(r), cy = y + h / 2, fx = x0 + sw * CLAMP(r->val, 0, 100) / 100;
      if (r->icon[0]) {
        if (hot && P.drag < 0) fill_round(c, PAD - 4, cy - 13, 26, 26, 0, C_HOVER);
        draw_icon(c, r->icon, PAD, cy - 9, 18);
      }
      fill(c, x0, cy - 1, sw, 2, 0xff999999);                       /* deslizador de Windows 10 */
      if (!r->muted) fill(c, x0, cy - 1, fx - x0, 2, C_ACCENT);
      fill_round(c, fx - 4, cy - 12, 8, 24, 4, r->muted ? 0xff999999 : i == P.drag ? C_WHITE : C_ACCENT);
      char t[16];
      if (P.kind == PANE_VOL && !r->muted) { /* solo el numero, grande */
        snprintf(t, sizeof t, "%d", r->val);
        text_px(c, 20, false, PW - PAD - text_px_width(c, 20, false, t), y, h, C_FG, t);
        break;
      }
      snprintf(t, sizeof t, r->muted ? "Muted" : "%d%%", r->val);
      text_draw(c, F_NORMAL, PW - PAD - VAL_W + 6, y, h, VAL_W, r->muted ? C_DIM : C_FG, t);
      break;
    }
    case R_CHOICE:
      if (hot) fill_round(c, PAD - 6, y + 2, w + 12, h - 4, 0, C_HOVER);
      if (r->on) fill(c, PAD - 6, y + 10, 3, h - 20, C_ACCENT);
      if (r->sub[0]) {
        text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + 4, y + 4, 20, w - 4, C_FG, r->text);
        text_draw(c, F_NORMAL, PAD + 4, y + 22, 18, w - 4, C_DIM, r->sub);
      } else text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + 4, y, h, w - 4, C_FG, r->text);
      break;
    case R_ITEM: {
      if (P.kind == PANE_LANG || P.kind == PANE_PROJ) {
        if (r->on || (hot && !r->off)) fill(c, 1, y, PW - 2, h, r->on ? C_ACCENT : C_MENU_HOT);
        if (P.kind == PANE_LANG) {
          text_draw(c, F_NORMAL, 20, y, h, 48, C_WHITE, r->icon);
          text_draw(c, F_NORMAL, 78, y + 9, 23, PW - 90, C_WHITE, r->text);
          text_draw(c, F_NORMAL, 78, y + 32, 23, PW - 90, r->on ? C_WHITE : 0xffbbbbbb, r->sub);
        } else {
          uint32_t col = r->off && !r->on ? C_DIM : C_WHITE;
          proj_glyph(c, 24, y + h / 2 - 10, r->id - 1, col);
          text_px(c, MAX(16, S.font_px), false, 94, y, h, col, r->text);
        }
        break;
      }
      if (hot && !r->off) fill_round(c, PAD - 6, y + 2, w + 12, h - 4, 0, C_HOVER);
      if (r->on) fill(c, PAD - 6, y + 10, 3, h - 20, C_ACCENT);
      int ix = r->icon[0] ? 32 : 4, tw = w - ix - (r->trash ? 28 : 0);
      if (r->icon[0]) draw_icon(c, r->icon, PAD + 2, y + (h - 20) / 2, 20);
      if (!r->sub[0]) text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + ix, y, h, tw, r->off ? C_DIM : C_FG, r->text);
      else {
        text_draw(c, r->on ? F_BOLD : F_NORMAL, PAD + ix, y + 4, 20, tw, C_FG, r->text);
        text_draw(c, F_NORMAL, PAD + ix, y + 22, 18, tw, C_DIM, r->sub);
      }
      if (r->trash) text_draw(c, F_NORMAL, PW - PAD - 18, y, h, 20, hot ? C_FG : C_DIM, "×");
      break;
    }
    case R_BUTTON: {
      int bw = text_width(c, F_NORMAL, r->text) + 32, bx = (PW - bw) / 2;
      fill_round(c, bx, y + 5, bw, h - 10, 4, hot ? C_HOVER : C_BTN);
      text_draw(c, F_NORMAL, bx + 16, y + 5, h - 10, bw - 32, C_FG, r->text);
      break;
    }
    case R_ENTRY: {
      int bw = 78, ew = w - bw - 8 - 30;
      fill_round(c, PAD, y + 6, ew, h - 12, 0, C_ACCENT);
      fill_round(c, PAD + 1, y + 7, ew - 2, h - 14, 0, C_BTN);
      char shown[160];
      if (P.show_pw) snprintf(shown, sizeof shown, "%s", P.pw);
      else { size_t n = 0; for (const char *s = P.pw; *s && n + 4 < sizeof shown; s++) if ((*s & 0xc0) != 0x80) { memcpy(shown + n, "\xe2\x80\xa2", 3); n += 3; } shown[n] = 0; }
      int tx = PAD + 10, tw = text_draw(c, F_NORMAL, tx, y + 6, h - 12, ew - 24, *P.pw ? C_FG : C_DIM, *P.pw ? shown : "Password");
      if (*P.pw) fill(c, MIN(tx + tw + 1, PAD + ew - 8), y + 14, 1, h - 28, C_FG);
      else fill(c, tx, y + 14, 1, h - 28, C_FG);
      draw_icon(c, P.show_pw ? "view-conceal-symbolic" : "view-reveal-symbolic", PAD + ew + 6, y + (h - 18) / 2, 18);
      fill_round(c, PW - PAD - bw, y + 6, bw, h - 12, 0, C_ACCENT);
      text_draw(c, F_NORMAL, PW - PAD - bw + 10, y + 6, h - 12, bw - 20, C_WHITE, "Connect");
      break;
    }
    }
  }
}

/* ================= entrada ================= */
static void act(Row *r, int part) {
  switch (P.kind) {
  case PANE_BAT: battery_act(r, part); break;
  case PANE_NOTIF: notif_act(r, part); break;
  case PANE_VOL: sound_act(r, part); break;
  case PANE_BT: bt_act(r, part); break;
  case PANE_NET: wifi_act(r, part); break;
  case PANE_CAL: cal_act(r, part); break;
  case PANE_LANG: {
    int id = r->id;
    pane_close();
    if (id == 100) open_settings("Keyboard & mouse");
    else layout_pick(id - 1);
    break;
  }
  case PANE_PROJ: proj_act(r, part); break;
  }
}
/* que parte de la fila: 1 = boton principal / enlace / icono, 2 = boton secundario */
static int part_at(Row *r, int x) {
  if (r->k == R_BTNS) {
    int bw = MAX(96, (int)strlen(r->text) * 7 + 28), bx = PW - PAD - bw; /* aprox. al ancho dibujado */
    if (x >= bx) return 1;
    if (r->sub[0] && x >= bx - 8 - MAX(96, (int)strlen(r->sub) * 7 + 28)) return 2;
    return 0;
  }
  if (r->k == R_TITLE) return r->sub[0] && x > PW - PAD - 90 ? 1 : 0;
  if (r->k == R_SLIDER) return r->icon[0] && x < PAD + 24 ? 1 : 0;
  return 0;
}
static void slide_to(int i, int x) {
  Row *r = &P.r[i];
  if (r->k == R_STEPS) {
    int v = CLAMP(((x - PAD - 6) * 2 + (PW - 2 * PAD - 12) / 2) / MAX(1, PW - 2 * PAD - 12), 0, 2);
    if (v != r->val) { r->val = v; surf_dirty(&P.surf); }
    return;
  }
  int v = CLAMP((x - slider_x0(r)) * 100 / MAX(1, slider_w(r)), P.kind == PANE_VOL ? 0 : 1, 100);
  if (v == r->val) return;
  r->val = v;
  if (r->muted && r->id < 3) vol_unmute[r->id] = true;
  r->muted = false;
  if (P.kind == PANE_VOL) sound_set(r->id, v);
  else set_brightness(v);
  surf_dirty(&P.surf);
}
static void pane_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  int i = row_at(x, y);
  if (i < 0) return;
  Row *r = &P.r[i];
  int part = part_at(r, x);
  switch (r->k) {
  case R_SLIDER:
    if (part) { act(r, 1); return; } /* icono: silenciar */
    P.drag = i;
    slide_to(i, x);
    break;
  case R_STEPS: P.drag = i; slide_to(i, x); break;
  case R_ITEM: act(r, r->trash && x > PW - PAD - 28 ? 1 : 0); break;
  case R_ENTRY: {
    int bw = 78, ew = PW - 2 * PAD - bw - 8 - 30;
    if (x > PW - PAD - bw) act(r, 1);
    else if (x > PAD + ew) act(r, 2);
    break;
  }
  case R_BTNS: case R_TITLE: if (part) act(r, part); break;
  case R_CAL: act(r, cal_part(x, y - row_y(i))); break;
  case R_CHOICE: case R_TOGGLE: case R_BUTTON: case R_HEAD: case R_LINK: act(r, 0); break;
  }
}
static void pane_release(Surf *f, int x, int y, uint32_t button) {
  if (P.drag < 0) return;
  Row *r = &P.r[P.drag];
  P.drag = -1;
  if (r->k == R_STEPS) { act(r, 0); return; } /* el modo se cambia al soltar: un solo aviso a D-Bus */
  if (P.kind == PANE_VOL) bar_refresh_volume();
  surf_dirty(f);
}
static void pane_motion(Surf *f, int x, int y) {
  if (P.drag >= 0) { slide_to(P.drag, x); return; }
  int i = row_at(x, y), part = 0;
  if (i >= 0) {
    Row *r = &P.r[i];
    part = r->k == R_CAL ? cal_part(x, y - row_y(i)) : part_at(r, x);
    int k = r->k;
    if (k == R_TEXT || k == R_SEP || k == R_ENTRY || k == R_STEPS) i = -1;
    else if ((k == R_SLIDER || k == R_BTNS || k == R_TITLE || k == R_CAL) && !part) i = -1;
  }
  if (i != P.hover || part != P.hpart) { P.hover = i; P.hpart = part; surf_dirty(f); }
}
static void pane_leave(Surf *f) {
  P.drag = -1;
  if (P.hover >= 0) { P.hover = -1; surf_dirty(f); }
}
static void pane_scroll(Surf *f, int x, int y, int dir) {
  int i = row_at(x, y);
  if (i >= 0 && P.r[i].k == R_CAL) { P.cal += dir > 0 ? 1 : -1; surf_dirty(f); return; } /* rueda: otro mes */
  if (i >= 0 && P.r[i].k == R_SLIDER) { /* rueda sobre un slider: cambia el valor */
    Row *r = &P.r[i];
    r->val = CLAMP(r->val - dir * 5, P.kind == PANE_VOL ? 0 : 1, 100);
    if (P.kind == PANE_VOL) { if (r->muted && r->id < 3) vol_unmute[r->id] = true; r->muted = false; sound_set(r->id, r->val); }
    else set_brightness(r->val);
    surf_dirty(f);
    return;
  }
  int max = MAX(0, content_h() - body_view());
  int s = CLAMP(P.scroll + dir * 44, 0, max);
  if (s != P.scroll) { P.scroll = s; surf_dirty(f); }
}
static void pane_scroll_px(Surf *f, int x, int y, double px) { /* fino, salvo sliders y calendario (por pasos) */
  static double acc;
  int i = row_at(x, y);
  if (i >= 0 && (P.r[i].k == R_CAL || P.r[i].k == R_SLIDER)) {
    acc += px;
    while (fabs(acc) >= 10) { int d = acc > 0 ? 1 : -1; acc -= d * 10; pane_scroll(f, x, y, d); }
    return;
  }
  int s = CLAMP(P.scroll + (int)lround(px), 0, MAX(0, content_h() - body_view()));
  if (s != P.scroll) { P.scroll = s; surf_dirty(f); }
}
static void pane_done(Surf *f) { pane_close(); }

static void build_rows(void) {
  P.n = 0;
  switch (P.kind) {
  case PANE_BAT: battery_rows(); break;
  case PANE_NOTIF: notif_rows(); break;
  case PANE_VOL: sound_rows(); break;
  case PANE_BT: bt_rows(); break;
  case PANE_NET: wifi_rows(); break;
  case PANE_CAL: cal_rows(); break;
  case PANE_LANG: language_rows(); break;
  case PANE_PROJ: proj_rows(); break;
  }
  lay();
}
/* Windows 10: todos pegados a la derecha, encima de la barra */
static int want_h(void) {
  int h = content_h();
  if (P.kind == PANE_NOTIF) h = MAX(h, 160); /* del tamano de lo que hay, no de toda la pantalla */
  if (P.kind == PANE_NET || (P.kind == PANE_BT && bt_shown_on)) h = MAX(h, 300); /* la lista llega despues; apagado no hay lista */
  if (P.kind == PANE_PROJ && P.bar && P.bar->out && P.bar->out->wall.h > BAR_H)
    return P.bar->out->wall.h - BAR_H;
  int limit = MAXH;
  if (P.bar && P.bar->out && P.bar->out->wall.h > BAR_H + 16)
    limit = MIN(limit, P.bar->out->wall.h - BAR_H - 8);
  return MIN(h, limit);
}
static void place_popup(bool create) {
  int ax = P.bar->w - PW;
  if (create) surf_popup(&P.surf, P.bar, ax, 0, PW, BAR_H, PW, P.h, !S.bar_top);
  else surf_popup_resize(&P.surf, ax, 0, PW, BAR_H, PW, P.h, !S.bar_top);
}
static void rebuild(void) {
  if (!P.open) return;
  int hover = P.hover;
  build_rows();
  int h = want_h();
  if (h != P.h && P.surf.xp) { P.h = h; place_popup(false); } /* la lista crecio o se encogio */
  P.hover = hover < P.n ? hover : -1;
  P.scroll = CLAMP(P.scroll, 0, MAX(0, content_h() - body_view()));
  surf_dirty(&P.surf);
}

void pane_close(void) {
  if (!P.open) return;
  P.clock_timer = sd_event_source_disable_unref(P.clock_timer);
  text_px_reset(); /* letra grande del reloj, la bateria y el volumen */
  P.open = false;
  P.drag = P.hover = -1;
  P.asking[0] = 0;
  explicit_bzero(P.pw, sizeof P.pw);
  kb_release();
  if (P.kb) {
    P.kb = false;
    if (P.bar && P.bar->ls) {
      zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
      wl_surface_commit(P.bar->s);
    }
  }
  surf_destroy(&P.surf);
  free(P.r); P.r = NULL; P.n = 0;
  audio_clear();
  free(outs); outs = NULL; nouts = 0;
  free(wnets); wnets = NULL; nwnets = 0;
  wifi_epoch++;
  free(wifi_known); wifi_known = NULL;
  bar_set_layer();
  bar_dirty_all(); /* el icono de avisos puede haber cambiado */
  malloc_trim(0); /* lo que se abrio y se cerro vuelve al sistema */
}

void pane_toggle(int kind, Surf *bar, int ax, int aw) {
  if (P.open && P.kind == kind) { pane_close(); return; }
  pane_close();
  menu_close();
  panel("close"); /* cierra Inicio y los paneles viejos */
  if (!bar->ls) return;
  P.kind = kind;
  P.bt_checked = false;
  P.cal = P.selected_date = 0;
  P.bar = bar;
  P.ax = ax; P.aw = aw;
  P.scroll = 0;
  P.status[0] = 0;
  P.expand = P.expand_in = false;
  P.sel[0] = 0;
  if (!(P.r = calloc(MAXROWS, sizeof *P.r))) return;
  P.open = true; /* los constructores pueden llamar rebuild */
  if (kind == PANE_VOL) audio_refresh();
  if (kind == PANE_NET) wifi_query(true);
  if (kind == PANE_NOTIF) notify_seen();
  if (kind == PANE_PROJ) proj_query();
  build_rows();
  if (!P.n) { P.open = false; free(P.r); P.r = NULL; return; }
  P.h = want_h(); /* lo que no cabe se desplaza con la rueda */
  surf_init(&P.surf);
  P.surf.paint = pane_paint;
  P.surf.press = pane_press;
  P.surf.release = pane_release;
  P.surf.motion = pane_motion;
  P.surf.leave = pane_leave;
  P.surf.scroll = pane_scroll;
  P.surf.scroll_px = pane_scroll_px;
  P.surf.closed = pane_done;
  bar_set_layer();
  place_popup(true);
  bar_dirty_all(); /* el boton de este panel queda marcado mientras esta abierto */
  kb_acquire(); /* Esc cierra */

}
