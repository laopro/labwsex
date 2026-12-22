/* Pantalla de bloqueo como Windows 10 (ext-session-lock-v1: labwc no muestra nada mas hasta desbloquear).
 * Primero la foto con la hora y la fecha grandes abajo a la izquierda; al tocar una tecla o el raton, el usuario
 * y la contrasena. El boton de apagar (abajo a la derecha) abre el mismo menu que Alt+F4 en el escritorio.
 * La contrasena la revisa PAM en un proceso aparte (la barra no se traba mientras tanto).
 * Si labwc-shell se cae bloqueado, labwc sigue bloqueado; al volver (el vigilante lo reabre) bloquea otra vez
 * porque existe el archivo labwc-locked. Solo ocupa memoria mientras esta bloqueado. */
#include "shell.h"
#include "ext-session-lock.h"
#include <malloc.h>
#include <xkbcommon/xkbcommon.h>
#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

enum { V_CLOCK, V_LOGIN };
enum { H_NONE, H_POWER, H_GO, H_BOX, H_MENU, H_LANG, H_ROW0 = 10, H_LROW0 = 30 };
typedef struct { Surf s; Output *o; pixman_image_t *bg; void *map; size_t mapn; } LS; /* map: bg viene del archivo preparado */
static struct {
  struct ext_session_lock_manager_v1 *mgr;
  struct ext_session_lock_v1 *lk;
  bool active, locked, busy, wrong, menu, lang; /* lang: la lista de idiomas abierta */
  LS *ls[8];
  int n;
  int view, hover, sel;
  char pw[256];
  int pwn;
  char name[128], user[64];
  uint64_t last; /* ultima tecla o clic (ms) */
  uint64_t since; /* cuando se bloqueo: las teclas de Win+L que siguen llegando no cuentan */
  sd_event_source *back_t;
} K;

/* el menucito del boton de apagar de Windows 10: Sleep, Shut down, Restart (Hibernate si se puede) */
typedef struct { const char *label, *icon, *act; } Act;
static const Act ACTS[] = {
    {"Sleep", "system-suspend", "suspend"},
    {"Hibernate", "system-hibernate", "hibernate"},
    {"Shut down", "system-shutdown", "poweroff"},
    {"Restart", "system-reboot", "reboot"},
};
static const Act *rows[4];
static int nrows;

static uint64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static char *marker(void) { return path_join(G.rt, "labwc-locked"); }
/* solo redibujar lo que cambia: escribir no repinta toda la pantalla */
struct Geo;
static void geo(Surf *f, struct Geo *g);
static void dirty_box(void);
static void dirty_hit(Surf *f, int h);
static void dirty_all(void) {
  for (int i = 0; i < K.n; i++) surf_dirty(&K.ls[i]->s);
}
bool lock_active(void) { return K.active; }

/* ---------- fondo: el de Settings > Lock screen (o el del escritorio), oscurecido ---------- */
static char *first_line(const char *file) {
  char *p = path_join(G.cfg, file), *s = read_file(p, NULL);
  free(p);
  if (s) s[strcspn(s, "\r\n")] = 0;
  return s;
}
static void bg_free(LS *l) {
  if (l->bg) pixman_image_unref(l->bg);
  if (l->map) munmap(l->map, l->mapn);
  l->bg = NULL; l->map = NULL;
}
/* El fondo ya escalado y oscurecido se guarda una vez en ~/.cache/labwc-shell/lock-ANCHOxALTO y se mapea: bloquear no
 * decodifica la foto y la memoria es cache de disco. Al final del archivo va de que foto salio (KEYN bytes). */
#define KEYN 512
static char *bg_file(int W, int H) {
  const char *x = getenv("XDG_CACHE_HOME");
  char *base = x && *x ? strdup(x) : path_join(G.home, ".cache"), *dir = path_join(base, "labwc-shell"), nm[48];
  mkdir(base, 0700); mkdir(dir, 0700);
  snprintf(nm, sizeof nm, "lock-%dx%d", W, H);
  char *p = path_join(dir, nm);
  free(base); free(dir);
  return p;
}
static bool bg_map(LS *l, int W, int H, const char *key) {
  bool half = G.rgb565;
  int stride = half ? (W * 2 + 3) & ~3 : W * 4;
  size_t n = (size_t)stride * H, tot = n + KEYN;
  char *p = bg_file(W, H);
  int fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  free(p);
  if (fd < 0) return false;
  struct stat st;
  void *m = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == (off_t)tot ? mmap(NULL, tot, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
  close(fd);
  if (m == MAP_FAILED) return false;
  if (memcmp((char *)m + n, key, KEYN)) { munmap(m, tot); return false; }
  l->bg = pixman_image_create_bits(half ? PIXMAN_r5g6b5 : PIXMAN_x8r8g8b8, W, H, m, stride);
  if (!l->bg) { munmap(m, tot); return false; }
  l->map = m; l->mapn = tot;
  return true;
}
static bool bg_save(LS *l, int W, int H, const char *key) {
  char *p = bg_file(W, H), *t = malloc(strlen(p) + 5);
  sprintf(t, "%s.tmp", p);
  unlink(t);
  int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  size_t n = (size_t)pixman_image_get_stride(l->bg) * H;
  bool ok = f && fwrite(pixman_image_get_data(l->bg), 1, n, f) == n && fwrite(key, 1, KEYN, f) == KEYN;
  if (f) ok &= fclose(f) == 0;
  if (ok) ok = rename(t, p) == 0;
  if (!ok) unlink(t);
  free(t); free(p);
  return ok;
}
static void make_bg(LS *l, int W, int H) {
  bg_free(l);
  bool half = G.rgb565; /* 16 bits con tramado, como el fondo del escritorio: la mitad de memoria */
  char *bg = first_line("lockscreen");
  if (!bg || !*bg || !strcmp(bg, "desktop")) { free(bg); bg = first_line("wallpaper"); }
  bool pic = bg && *bg && *bg != '#';
  char key[KEYN] = "";
  struct stat st;
  bool cache = pic && stat(bg, &st) == 0 && strlen(bg) < KEYN - 100;
  if (cache) {
    snprintf(key, sizeof key, "1 %d %d %lld %lld.%ld %s", half, S.lock_dim, (long long)st.st_size, (long long)st.st_mtim.tv_sec, st.st_mtim.tv_nsec, bg);
    if (bg_map(l, W, H, key)) { free(bg); return; }
  }
  l->bg = pixman_image_create_bits(half ? PIXMAN_r5g6b5 : PIXMAN_x8r8g8b8, W, H, NULL, half ? (W * 2 + 3) & ~3 : W * 4);
  if (!l->bg) { free(bg); return; }
  if (half) pixman_image_set_dither(l->bg, PIXMAN_DITHER_ORDERED_BLUE_NOISE_64);
  uint32_t col = 0xff1f2228;
  bool img = false;
  if (pic) img = image_cover(bg, l->bg);
  else if (bg && *bg == '#') col = 0xff000000 | (uint32_t)strtoul(bg + 1, NULL, 16);
  free(bg);
  Ctx c = {l->bg, 1};
  if (!img) fill(&c, 0, 0, W, H, col);
  else if (S.lock_dim > 0) fill(&c, 0, 0, W, H, (uint32_t)(S.lock_dim * 255 / 100) << 24);
  if (img && cache && bg_save(l, W, H, key)) {
    pixman_image_t *mem = l->bg;
    l->bg = NULL;
    if (bg_map(l, W, H, key)) pixman_image_unref(mem); else l->bg = mem;
  }
}
void lock_trim(void) { /* quieta: el fondo se vuelve a mapear en el siguiente dibujo (el que no se pudo guardar se queda) */
  for (int i = 0; i < K.n; i++) if (K.ls[i]->map) bg_free(K.ls[i]);
}

/* ---------- medidas (las usan dibujo y clics) ---------- */
typedef struct Geo { int av, at, bx, by, bw, bh, px, py, ps, mx, my, mw, mh, lx, lw, nx, ny, nw, nh, nl; } Geo;
#define LROW_H 60
#define ROW_H 40
#define TITLE_H 4 /* margen de arriba y abajo del menu (sin titulo, como Windows) */
static void geo(Surf *f, struct Geo *g) {
  g->av = 192;
  g->at = f->h / 2 - 210;
  g->bw = 300; g->bh = 36;
  g->bx = (f->w - g->bw) / 2;
  g->by = g->at + g->av + 84;
  g->ps = 44;
  g->px = f->w - g->ps - 24;
  g->py = f->h - g->ps - 24;
  g->lw = *bar_layout_name() ? 64 : 0; /* idioma, a la izquierda del boton de apagar (como Windows) */
  g->lx = g->px - g->lw - 8;
  g->mw = 160; /* encima del boton, pegado a su derecha */
  g->mh = TITLE_H + nrows * ROW_H + TITLE_H;
  g->mx = g->px + g->ps - g->mw;
  g->my = g->py - g->mh - 6;
  g->nl = 0; /* lista de idiomas, como la de Windows: encima del boton del idioma */
  while (layout_code(g->nl)) g->nl++;
  g->nw = 320;
  g->nh = TITLE_H + g->nl * LROW_H + TITLE_H;
  g->nx = MAX(8, g->lx + g->lw - g->nw);
  g->ny = g->py - g->nh - 6;
}
static void dirty_box(void) { /* caja de la contrasena, "Welcome" y el aviso de abajo */
  for (int i = 0; i < K.n; i++) {
    Surf *f = &K.ls[i]->s;
    Geo g;
    geo(f, &g);
    surf_dirty_rect(f, f->w / 2 - 260, g.by - 2, 520, g.bh + 48);
  }
}
static void dirty_hit(Surf *f, int h) {
  Geo g;
  geo(f, &g);
  if (h == H_POWER) surf_dirty_rect(f, g.px, g.py, g.ps, g.ps);
  else if (h == H_LANG) surf_dirty_rect(f, g.lx, g.py, g.lw, g.ps);
  else if (h == H_GO || h == H_BOX) surf_dirty_rect(f, g.bx, g.by, g.bw, g.bh);
  else if (h >= H_LROW0) surf_dirty_rect(f, g.nx, g.ny, g.nw, g.nh);
  else if (h >= H_MENU) surf_dirty_rect(f, g.mx, g.my, g.mw, g.mh);
}
static bool in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
static int hit(Surf *f, int x, int y) {
  if (K.view != V_LOGIN) return H_NONE;
  Geo g;
  geo(f, &g);
  if (K.menu) {
    if (!in(x, y, g.mx, g.my, g.mw, g.mh)) return H_NONE;
    int r = (y - g.my - TITLE_H) / ROW_H;
    return y >= g.my + TITLE_H && r >= 0 && r < nrows ? H_ROW0 + r : H_MENU;
  }
  if (K.lang && in(x, y, g.nx, g.ny, g.nw, g.nh)) {
    int r = (y - g.ny - TITLE_H) / LROW_H;
    return y >= g.ny + TITLE_H && r >= 0 && r < g.nl ? H_LROW0 + r : H_MENU;
  }
  if (in(x, y, g.px, g.py, g.ps, g.ps)) return H_POWER;
  if (g.lw && in(x, y, g.lx, g.py, g.lw, g.ps)) return H_LANG;
  if (!K.busy && in(x, y, g.bx + g.bw - g.bh, g.by, g.bh, g.bh)) return H_GO;
  if (!K.busy && in(x, y, g.bx, g.by, g.bw, g.bh)) return H_BOX;
  return H_NONE;
}

/* ---------- dibujo ---------- */
static void center(Ctx *c, int px, bool light, int cx, int y, int h, uint32_t col, const char *s) {
  text_px(c, px, light, cx - text_px_width(c, px, light, s) / 2, y, h, col, s);
}
static void paint_clock(Surf *f, Ctx *c) {
  time_t t = time(NULL);
  struct tm tm;
  localtime_r(&t, &tm);
  char hm[32], day[96];
  strftime(hm, sizeof hm, S.clock24 ? "%H:%M" : "%I:%M", &tm);
  strftime(day, sizeof day, "%A, %B %e", &tm);
  for (char *q = strstr(day, "  "); q; q = strstr(q, "  ")) memmove(q, q + 1, strlen(q));
  int tp = MAX(48, f->h * 12 / 100), dp = MAX(20, f->h * 45 / 1000), x = MAX(24, f->h * 45 / 1000);
  int dh = dp * 14 / 10, th = tp * 12 / 10;
  int dy = f->h - f->h * 9 / 100 - dh, ty = dy - th + tp / 10;
  text_px(c, tp, true, x - tp / 30, ty, th, C_WHITE, hm[0] == '0' && !S.clock24 ? hm + 1 : hm);
  text_px(c, dp, false, x, dy, dh, C_WHITE, day);
}
static void paint_avatar(Ctx *c, int cx, int top, int d) {
  fill_round(c, cx - d / 2, top, d, d, d / 2, 0xff8f8f8f);
  int hd = d * 36 / 100, bw = d * 60 / 100, bh = d * 28 / 100;
  fill_round(c, cx - hd / 2, top + d * 18 / 100, hd, hd, hd / 2, 0xffe8e8e8);
  fill_round(c, cx - bw / 2, top + d * 60 / 100, bw, bh, bh / 2, 0xffe8e8e8);
}
static void paint_menu(Surf *f, Ctx *c, Geo *g) {
  fill(c, g->mx, g->my, g->mw, g->mh, 0xff767676); /* borde gris de 1 px */
  fill(c, g->mx + 1, g->my + 1, g->mw - 2, g->mh - 2, 0xff2b2b2b);
  for (int i = 0; i < nrows; i++) {
    int y = g->my + TITLE_H + i * ROW_H;
    if (K.hover == H_ROW0 + i || (K.hover < H_ROW0 && K.sel == i)) fill(c, g->mx + 1, y, g->mw - 2, ROW_H, 0xff414141);
    text_draw(c, F_NORMAL, g->mx + 12, y, ROW_H, g->mw - 24, C_FG, rows[i]->label);
  }
}
static void paint_langs(Surf *f, Ctx *c, Geo *g) {
  fill(c, g->nx, g->ny, g->nw, g->nh, 0xff767676);
  fill(c, g->nx + 1, g->ny + 1, g->nw - 2, g->nh - 2, 0xff2b2b2b);
  for (int i = 0; i < g->nl; i++) {
    const char *abbr, *name, *kb;
    layout_info(i, &abbr, &name, &kb);
    int y = g->ny + TITLE_H + i * LROW_H;
    bool on = !strcmp(layout_code(i), bar_layout_name());
    if (on) fill(c, g->nx + 1, y, g->nw - 2, LROW_H, C_ACCENT);
    else if (K.hover == H_LROW0 + i) fill(c, g->nx + 1, y, g->nw - 2, LROW_H, 0xff414141);
    text_draw(c, F_NORMAL, g->nx + 14, y, LROW_H, 50, C_FG, abbr);
    char kbl[96];
    snprintf(kbl, sizeof kbl, "%s keyboard", kb);
    text_draw(c, F_NORMAL, g->nx + 72, y + 8, 22, g->nw - 84, C_FG, name);
    text_draw(c, F_NORMAL, g->nx + 72, y + 30, 22, g->nw - 84, on ? C_FG : 0xffa6a6a6, kbl);
  }
}
static void paint_login(Surf *f, Ctx *c) {
  Geo g;
  geo(f, &g);
  int cx = f->w / 2;
  fill(c, 0, 0, f->w, f->h, 0x59000000); /* Windows lo difumina; aqui solo mas oscuro */
  paint_avatar(c, cx, g.at, g.av);
  center(c, 34, false, cx, g.at + g.av + 14, 52, C_WHITE, K.name);
  if (K.busy) center(c, 20, false, cx, g.by, g.bh, C_WHITE, "Welcome");
  else {
    fill(c, g.bx, g.by, g.bw, g.bh, K.hover == H_BOX ? 0xffffffff : 0xccffffff);
    fill(c, g.bx + 2, g.by + 2, g.bw - 4, g.bh - 4, 0xf5ffffff);
    if (!K.pwn) text_px(c, 15, false, g.bx + 10, g.by, g.bh, 0xff6d6d6d, "Password");
    else {
      char dots[3 * 40 + 1] = "";
      for (int i = 0, n = 0; n < K.pwn && i < 40; i++) { /* un punto por letra (no por byte) */
        strcat(dots, "●");
        for (n++; n < K.pwn && ((unsigned char)K.pw[n] & 0xc0) == 0x80; n++) {}
        if (n >= K.pwn) break;
      }
      text_px(c, 10, false, g.bx + 10, g.by, g.bh, 0xff1a1a1a, dots);
    }
    int ax = g.bx + g.bw - g.bh;
    bool hot = K.hover == H_GO;
    fill(c, ax, g.by + 2, g.bh - 2, g.bh - 4, hot ? C_ACCENT : 0xffdedede);
    center(c, 18, false, ax + g.bh / 2 - 1, g.by, g.bh, hot ? C_WHITE : 0xff1a1a1a, "→");
    if (K.wrong) center(c, 15, false, cx, g.by + g.bh + 12, 24, C_WHITE, "The password is incorrect. Try again.");
  }
  if (g.lw) {
    if (K.hover == H_LANG) fill_round(c, g.lx, g.py, g.lw, g.ps, 4, 0x40ffffff);
    const char *abbr = bar_layout_name(), *nm, *kb; /* "ENG", como Windows */
    for (int i = 0; layout_code(i); i++) if (!strcmp(layout_code(i), bar_layout_name())) layout_info(i, &abbr, &nm, &kb);
    if (K.lang) fill_round(c, g.lx, g.py, g.lw, g.ps, 4, 0x40ffffff);
    center(c, 15, false, g.lx + g.lw / 2, g.py, g.ps, C_WHITE, abbr);
  }
  if (K.hover == H_POWER || K.menu) fill_round(c, g.px, g.py, g.ps, g.ps, 4, 0x40ffffff);
  pixman_image_t *ic = icon_get("system-shutdown-symbolic", 24 * c->s, NULL);
  if (ic) icon_draw(c, ic, g.px + (g.ps - 24) / 2, g.py + (g.ps - 24) / 2, 24);
  if (K.menu) paint_menu(f, c, &g);
  if (K.lang) paint_langs(f, c, &g);
}
static void paint(Surf *f, Ctx *c) {
  LS *l = f->data;
  int W = f->w * c->s, H = f->h * c->s;
  if (!l->bg || pixman_image_get_width(l->bg) != W || pixman_image_get_height(l->bg) != H) make_bg(l, W, H);
  if (l->bg) pixman_image_composite32(PIXMAN_OP_SRC, l->bg, NULL, c->img, 0, 0, 0, 0, 0, 0, W, H);
  else fill(c, 0, 0, f->w, f->h, 0xff1f2228);
  if (K.view == V_CLOCK) paint_clock(f, c);
  else paint_login(f, c);
}

/* ---------- desbloquear ---------- */
static void teardown(bool unlock) {
  if (K.lk) {
    if (unlock) ext_session_lock_v1_unlock_and_destroy(K.lk);
    else ext_session_lock_v1_destroy(K.lk);
  }
  K.lk = NULL;
  for (int i = 0; i < K.n; i++) {
    surf_destroy(&K.ls[i]->s);
    bg_free(K.ls[i]);
    free(K.ls[i]);
  }
  K.n = 0;
  if (K.back_t) { sd_event_source_disable_unref(K.back_t); K.back_t = NULL; }
  explicit_bzero(K.pw, sizeof K.pw);
  K.pwn = 0;
  K.active = K.locked = K.busy = K.menu = K.lang = K.wrong = false;
  char *m = marker();
  unlink(m);
  free(m);
  wl_display_flush(G.dpy);
  kb_release();
  text_px_reset();
  icons_reset();
  bar_dirty_all();
  malloc_trim(0);
}

/* PAM en un proceso aparte: el padre solo espera la respuesta */
static int conv(int n, const struct pam_message **msg, struct pam_response **resp, void *pw) {
  if (!resp || !msg || n < 1 || n > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
  struct pam_response *r = calloc(n, sizeof *r);
  if (!r) return PAM_BUF_ERR;
  for (int i = 0; i < n; i++) {
    if (!msg[i]) goto fail;
    switch (msg[i]->msg_style) {
    case PAM_PROMPT_ECHO_OFF: r[i].resp = strdup(pw); break;
    case PAM_PROMPT_ECHO_ON: r[i].resp = strdup(K.user); break;
    case PAM_ERROR_MSG: case PAM_TEXT_INFO: continue;
    default: goto fail;
    }
    if (!r[i].resp) goto fail;
  }
  *resp = r;
  return PAM_SUCCESS;
fail:
  for (int i = 0; i < n; i++) if (r[i].resp) {
    explicit_bzero(r[i].resp, strlen(r[i].resp));
    free(r[i].resp);
  }
  free(r);
  return PAM_CONV_ERR;
}
static uintptr_t attempt;
static void auth_done(int st, void *u) {
  if (!K.active || !K.busy || (uintptr_t)u != attempt) return;
  K.busy = false;
  if (WIFEXITED(st) && WEXITSTATUS(st) == 0) { teardown(true); return; }
  K.wrong = true;
  dirty_box();
}
static void submit(void) {
  if (K.busy || !K.pwn || !K.user[0]) return;
  attempt++;
  K.busy = true;
  K.wrong = false;
  pid_t p = fork();
  if (p == 0) {
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    const char *svc = access("/etc/pam.d/swaylock", F_OK) == 0 ? "swaylock" : "login";
    struct pam_conv c = {conv, K.pw};
    pam_handle_t *h = NULL;
    int r = pam_start(svc, K.user, &c, &h);
    if (r == PAM_SUCCESS) r = pam_authenticate(h, 0);
    if (r == PAM_SUCCESS) pam_setcred(h, PAM_REFRESH_CRED);
    if (h) pam_end(h, r);
    explicit_bzero(K.pw, sizeof K.pw);
    _exit(r == PAM_SUCCESS ? 0 : 1);
  }
  explicit_bzero(K.pw, sizeof K.pw);
  K.pwn = 0;
  if (p < 0) { K.busy = false; K.wrong = true; }
  else wait_child(p, auth_done, (void *)attempt);
  dirty_box();
}

/* tras un minuto sin tocar nada vuelve la hora (como Windows) */
static void to_clock(void) {
  K.view = V_CLOCK;
  K.menu = K.wrong = false;
  explicit_bzero(K.pw, sizeof K.pw);
  K.pwn = 0;
  K.hover = H_NONE;
  dirty_all();
}
static int back_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  K.back_t = NULL;
  if (!K.active || K.view != V_LOGIN) return 0;
  uint64_t idle = now_ms() - K.last;
  if (K.busy || idle < 60000) K.back_t = timer_after(K.busy ? 60000 : 60000 - idle, back_fire, NULL);
  else to_clock();
  return 0;
}
static void touched(void) {
  K.last = now_ms();
  if (!K.back_t) K.back_t = timer_after(60000, back_fire, NULL);
}
static void to_login(void) {
  K.view = V_LOGIN;
  dirty_all();
}

static void run(int i) {
  if (i < 0 || i >= nrows) return;
  const char *a = rows[i]->act;
  K.menu = false;
  to_clock();
  if (!strcmp(a, "reboot") || !strcmp(a, "poweroff")) {
    const char *v[] = {"systemctl", a, NULL};
    spawn(v, -1);
  } else power_do(a);
}

/* ---------- entrada ---------- */
static void l_press(Surf *f, int x, int y, uint32_t button, uint32_t serial) {
  touched();
  if (K.view == V_CLOCK) { if (now_ms() - K.since >= 1500) to_login(); return; } /* al abrir la tapa llegan clics sueltos */
  int h = hit(f, x, y);
  if (K.menu) {
    if (h >= H_ROW0) run(h - H_ROW0);
    else if (h != H_MENU) K.menu = false;
  } else if (h == H_POWER) { K.menu = true; K.lang = false; K.sel = -1; }
  else if (h == H_GO) submit();
  else if (K.lang && h >= H_LROW0) { layout_pick(h - H_LROW0); K.lang = false; }
  else if (h == H_LANG) K.lang = !K.lang;
  else if (K.lang && h != H_MENU) K.lang = false;
  dirty_all();
}
static void l_motion(Surf *f, int x, int y) {
  int h = hit(f, x, y);
  if (h != K.hover) { dirty_hit(f, K.hover); dirty_hit(f, h); K.hover = h; }
}
static void l_leave(Surf *f) {
  if (K.hover != H_NONE) { dirty_hit(f, K.hover); K.hover = H_NONE; }
}
static void pw_add(const char *u) {
  size_t l = strlen(u);
  if (K.pwn + l < sizeof K.pw) { memcpy(K.pw + K.pwn, u, l); K.pwn += l; K.pw[K.pwn] = 0; }
}
void lock_key(uint32_t sym, const char *u) {
  if (!K.active) return;
  touched();
  if (sym >= XKB_KEY_ISO_Lock && sym <= XKB_KEY_ISO_Last_Group_Lock) bar_layout_changed(); /* Win+Espacio: bloqueado no avisa a la barra */
  bool text = (unsigned char)u[0] >= 0x20 && u[0] != 0x7f && !kb_ctrl();
  if (sym == XKB_KEY_XF86PowerOff) { power_key(); return; } /* lo que diga Settings > Power */
  if (K.view == V_CLOCK) {
    bool mod = (sym >= XKB_KEY_Shift_L && sym <= XKB_KEY_Hyper_R) || (sym >= 0x1008ff00 && sym <= 0x1008ffff); /* XF86WakeUp, tapa, Fn... */
    if (mod || now_ms() - K.since < 1500) return; /* Super, Shift... o lo que quedo de Win+L: sigue el reloj */
    to_login();
    if (text) pw_add(u); /* la primera tecla ya cuenta para la contrasena */
    return;
  }
  if (K.busy) return;
  if (K.menu) {
    if (sym == XKB_KEY_Escape) K.menu = false;
    else if (sym == XKB_KEY_Up) K.sel = K.sel < 0 ? nrows - 1 : (K.sel + nrows - 1) % nrows;
    else if (sym == XKB_KEY_Down || sym == XKB_KEY_Tab) K.sel = (K.sel + 1) % nrows;
    else if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) && K.sel >= 0) run(K.sel);
    K.hover = H_NONE;
    dirty_all();
    return;
  } else if (sym == XKB_KEY_Escape && K.lang) { K.lang = false; dirty_all(); return; }
  else if (sym == XKB_KEY_Escape) { if (K.pwn || K.wrong) { explicit_bzero(K.pw, sizeof K.pw); K.pwn = 0; K.wrong = false; } else to_clock(); }
  else if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) submit();
  else if (sym == XKB_KEY_BackSpace) {
    if (kb_ctrl()) K.pwn = 0;
    else while (K.pwn > 0 && ((unsigned char)K.pw[--K.pwn] & 0xc0) == 0x80) {}
    explicit_bzero(K.pw + K.pwn, sizeof K.pw - K.pwn);
  } else if (kb_ctrl() && (sym == XKB_KEY_u || sym == XKB_KEY_U)) { explicit_bzero(K.pw, sizeof K.pw); K.pwn = 0; }
  else if (text) { pw_add(u); K.wrong = false; }
  if (K.view == V_LOGIN) dirty_box();
}
void lock_power_menu(void) {
  if (!K.active || K.busy) return;
  K.view = V_LOGIN;
  K.menu = !K.menu;
  K.sel = -1;
  K.hover = H_NONE;
  dirty_all();
}
void lock_resumed(void) { /* al despertar: el reloj otra vez, como Windows, y lo que llegue al abrir la tapa no cuenta */
  if (!K.active || K.busy) return;
  K.since = now_ms();
  if (K.view == V_CLOCK && !K.menu && !K.lang) return;
  explicit_bzero(K.pw, sizeof K.pw);
  K.pwn = 0;
  K.menu = K.lang = K.wrong = false;
  K.view = V_CLOCK;
  dirty_all();
}
void lock_dirty(void) { /* cambio el idioma */
  if (K.lang) { dirty_all(); return; }
  for (int i = 0; i < K.n; i++) dirty_hit(&K.ls[i]->s, H_LANG);
}
void lock_tick(void) { /* la hora: solo la esquina de abajo a la izquierda */
  if (!K.active || K.view != V_CLOCK) return;
  for (int i = 0; i < K.n; i++) {
    Surf *f = &K.ls[i]->s;
    surf_dirty_rect(f, 0, f->h / 2, f->w * 2 / 3, f->h - f->h / 2);
  }
}

/* ---------- bloquear ---------- */
static void lk_locked(void *d, struct ext_session_lock_v1 *l) {
  K.locked = true;
  lock_locked();
}
static void lk_finished(void *d, struct ext_session_lock_v1 *l) {
  bool was = K.locked;
  teardown(false);
  if (!was) lock_fallback(); /* labwc no quiso: que bloquee swaylock */
}
static const struct ext_session_lock_v1_listener LK_EV = {lk_locked, lk_finished};

static void add_surfaces(void) {
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    bool has = false;
    for (int i = 0; i < K.n; i++) has |= K.ls[i]->o == o;
    if (has || K.n >= 8) continue;
    LS *l = calloc(1, sizeof *l);
    surf_init(&l->s);
    l->o = o;
    l->s.data = l;
    l->s.paint = paint;
    l->s.press = l_press;
    l->s.motion = l_motion;
    l->s.leave = l_leave;
    l->s.opaque = true;
    l->s.rgb565 = true;
    surf_lock(&l->s, o, K.lk);
    K.ls[K.n++] = l;
  }
}
void lock_output_gone(Output *o) {
  for (int i = 0; i < K.n; i++)
    if (K.ls[i]->o == o) {
      surf_destroy(&K.ls[i]->s);
      bg_free(K.ls[i]);
      free(K.ls[i]);
      K.ls[i--] = K.ls[--K.n];
    }
}
void lock_now(void) {
  if (K.active) {
    if (K.locked) lock_locked();
    add_surfaces();
    return;
  }
  if (!G.lock_name || !G.comp) { lock_fallback(); return; }
  if (!K.mgr) K.mgr = wl_registry_bind(G.reg, G.lock_name, &ext_session_lock_manager_v1_interface, 1);
  shell_command("close"); /* menus y paneles abiertos */
  nrows = 0;
  for (size_t i = 0; i < sizeof ACTS / sizeof *ACTS; i++)
    if (strcmp(ACTS[i].act, "hibernate") || can_hibernate()) rows[nrows++] = &ACTS[i];
  struct passwd *pw = getpwuid(getuid());
  snprintf(K.user, sizeof K.user, "%s", pw ? pw->pw_name : "");
  size_t gl = pw && pw->pw_gecos ? strcspn(pw->pw_gecos, ",") : 0;
  if (gl) snprintf(K.name, sizeof K.name, "%.*s", (int)gl, pw->pw_gecos);
  else snprintf(K.name, sizeof K.name, "%s", K.user);
  K.lk = ext_session_lock_manager_v1_lock(K.mgr);
  ext_session_lock_v1_add_listener(K.lk, &LK_EV, NULL);
  K.active = true;
  K.locked = K.busy = K.menu = K.lang = K.wrong = false;
  K.view = V_CLOCK;
  K.since = now_ms();
  K.hover = H_NONE;
  K.pwn = 0;
  char *m = marker();
  int fd = open(m, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
  if (fd >= 0) close(fd);
  free(m);
  add_surfaces();
  kb_acquire();
}
void lock_init(void) {
  char *m = marker();
  bool was = access(m, F_OK) == 0;
  free(m);
  if (was) lock_now();
}
