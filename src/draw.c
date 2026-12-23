/* Dibujo: rectangulos, texto (fcft), iconos del tema (SVG con nanosvg, PNG/JPG con stb_image) */
#include "shell.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <jpeglib.h>
#include <dlfcn.h>
#include <fontconfig/fontconfig.h>
#include <sys/stat.h>
#include <unistd.h>
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include "vendor/nanosvg.h"
#include "vendor/nanosvgrast.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG /* solo si falta libjpeg */
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "vendor/stb_image.h"

/* ---------- colores y rectangulos ---------- */
static pixman_color_t color(uint32_t argb) {
  uint32_t a = argb >> 24, r = argb >> 16 & 255, g = argb >> 8 & 255, b = argb & 255;
  return (pixman_color_t){r * a / 255 * 257, g * a / 255 * 257, b * a / 255 * 257, a * 257};
}
static void rect_px(pixman_image_t *img, int x, int y, int w, int h, uint32_t argb) {
  /* pixman no recorta al borde de la imagen: dibujar fuera escribe en memoria ajena (se caia el recorte de pantalla) */
  int W = pixman_image_get_width(img), H = pixman_image_get_height(img);
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  w = MIN(w, W - x); h = MIN(h, H - y);
  if (w <= 0 || h <= 0) return;
  pixman_color_t c = color(argb);
  pixman_box32_t b = {x, y, x + w, y + h};
  pixman_image_fill_boxes((argb >> 24) == 255 ? PIXMAN_OP_SRC : PIXMAN_OP_OVER, img, &c, 1, &b);
}
void fill(Ctx *c, int x, int y, int w, int h, uint32_t argb) { rect_px(c->img, x * c->s, y * c->s, w * c->s, h * c->s, argb); }
void frame(Ctx *c, int x, int y, int w, int h, uint32_t argb) { /* marco de 1 px */
  fill(c, x, y, w, 1, argb); fill(c, x, y + h - 1, w, 1, argb);
  fill(c, x, y, 1, h, argb); fill(c, x + w - 1, y, 1, h, argb);
}
void draw_icon(Ctx *c, const char *name, int x, int y, int px) {
  pixman_image_t *img = icon_get(name, px * c->s, NULL);
  if (img) icon_draw(c, img, x, y, px);
}
void fill_round(Ctx *c, int x, int y, int w, int h, int r, uint32_t argb) {
  int s = c->s, X = x * s, Y = y * s, W = w * s, H = h * s, R = r * s;
  for (int i = 0; i < R; i++) {
    double dy = R - i - 0.5;
    int in = (int)lround(R - sqrt((double)R * R - dy * dy));
    rect_px(c->img, X + in, Y + i, W - 2 * in, 1, argb);
    rect_px(c->img, X + in, Y + H - 1 - i, W - 2 * in, 1, argb);
  }
  rect_px(c->img, X, Y + R, W, H - 2 * R, argb);
}

/* ---------- texto ---------- */
static struct fcft_font *fonts[4]; /* una sola fuente por escala */
#define NBIG 10
static struct { struct fcft_font *f; int px; bool light; } big[NBIG]; /* letra de cualquier tamano (pantalla de bloqueo) */
static int big_next;
void text_px_reset(void) {
  for (int i = 0; i < NBIG; i++) if (big[i].f) { fcft_destroy(big[i].f); big[i].f = NULL; }
  big_next = 0;
}
void fonts_reset(void) {
  for (int i = 0; i < 4; i++) if (fonts[i]) { fcft_destroy(fonts[i]); fonts[i] = NULL; }
}
static uint32_t utf8_next(const char **p) {
  const unsigned char *s = (const unsigned char *)*p;
  uint32_t c = *s++;
  int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
  if (n) c &= 0x3f >> n;
  for (; n && (*s & 0xc0) == 0x80; n--) c = c << 6 | (*s++ & 0x3f);
  *p = (const char *)s;
  return c;
}
/* Fontconfig guarda ~1.5 MB (sus reglas y un patron por cada fuente de respaldo del sistema) aunque se use una sola.
 * Aqui se consulta completo solo un momento y se queda una configuracion minima con las fuentes que hacen falta: Noto Sans
 * y, cuando un texto trae letras que no tiene (emoji, chino, arabe...), la que elegiria el sistema para ellas. */
#define NFACE 24
static FcConfig *mini;
static FcPattern *face[NFACE]; /* en el orden en que las prefiere el sistema */
static int face_rank[NFACE], nface;
static char *font_name;        /* familias + suavizado: lo que se le pide a fcft */
static FcCharSet *known;       /* letras fuera de Noto Sans ya resueltas: las que gana cada fuente cargada, y las que nadie tiene */
static bool mini_off;          /* algo fallo: fontconfig normal */
static bool cp_missing(uint32_t cp) {
  FcCharSet *cs;
  if (nface && FcPatternGetCharSet(face[0], FC_CHARSET, 0, &cs) == FcResultMatch && FcCharSetHasChar(cs, cp)) return false;
  return !known || !FcCharSetHasChar(known, cp);
}
/* la fuente i del sistema queda cargada: apuntar las letras que le tocan (las que no tiene ninguna mas preferida). Asi un
 * emoji no sale en blanco y negro solo porque una fuente de simbolos ya cargada tambien lo trae */
static bool is_color(FcPattern *p) { FcBool b; return FcPatternGetBool(p, FC_COLOR, 0, &b) == FcResultMatch && b; }
static void known_add(FcFontSet *all, int i) {
  FcCharSet *cs, *t, *w;
  if (FcPatternGetCharSet(all->fonts[i], FC_CHARSET, 0, &cs) != FcResultMatch) return;
  w = FcCharSetCopy(cs);
  bool col = is_color(all->fonts[i]); /* la de color solo cede letras a otra de color que vaya antes */
  for (int j = 0; j < all->nfont && w; j++) /* fcft prefiere la fuente a color para los emoji, aunque vaya despues */
    if (j != i && (is_color(all->fonts[j]) ? j < i || !col : j < i && !col) && FcPatternGetCharSet(all->fonts[j], FC_CHARSET, 0, &cs) == FcResultMatch && FcCharSetIntersectCount(w, cs)) {
      t = FcCharSetSubtract(w, cs);
      FcCharSetDestroy(w);
      w = t;
    }
  if (!w) return;
  FcCharSetMerge(known, w, NULL);
  FcCharSetDestroy(w);
}
static bool face_add(FcPattern *p, int rank) {
  for (int i = 0; i < nface; i++) if (face_rank[i] == rank) return true;
  if (nface == NFACE) return false;
  int i = nface++;
  for (; i > 0 && face_rank[i - 1] > rank; i--) { face[i] = face[i - 1]; face_rank[i] = face_rank[i - 1]; }
  face[i] = FcPatternDuplicate(p);
  face_rank[i] = rank;
  return true;
}
static FcPattern *font_query(FcConfig *full, const char *q) {
  FcPattern *p = FcNameParse((const FcChar8 *)q);
  FcConfigSubstitute(full, p, FcMatchPattern);
  FcDefaultSubstitute(p);
  return p;
}
static bool mini_apply(FcPattern *look, const char *saved) { /* mini nueva con las fuentes de face[]; look: suavizado que dicta el sistema */
  FcConfig *c = FcConfigCreate();
  if (!c) return false;
  FcConfigAppFontAddDir(c, (const FcChar8 *)"/nonexistent/labwc-shell"); /* crea la lista de fuentes, vacia */
  FcFontSet *set = FcConfigGetFonts(c, FcSetApplication);
  if (!set) { FcConfigDestroy(c); return false; }
  FcPattern *n = FcPatternCreate();
  for (int i = 0; i < nface; i++) {
    FcChar8 *fam;
    FcPatternReference(face[i]);
    FcFontSetAdd(set, face[i]);
    if (FcPatternGetString(face[i], FC_FAMILY, 0, &fam) == FcResultMatch) FcPatternAddString(n, FC_FAMILY, fam);
  }
  if (!saved) {
  static const char *const keep[] = {FC_ANTIALIAS, FC_HINTING, FC_HINT_STYLE, FC_AUTOHINT, FC_RGBA, FC_LCD_FILTER, FC_EMBEDDED_BITMAP};
  for (int i = 0; i < 7; i++) { FcValue v; if (FcPatternGet(look, keep[i], 0, &v) == FcResultMatch) FcPatternAdd(n, keep[i], v, FcTrue); }
  }
  char *nm = saved ? strdup(saved) : (char *)FcNameUnparse(n);
  FcPatternDestroy(n);
  if (!nm || !FcConfigSetCurrent(c)) { free(nm); FcConfigDestroy(c); return false; }
  FcConfigDestroy(c); /* SetCurrent ya tomo la suya */
  mini = c;
  free(font_name);
  font_name = nm;
  return true;
}
/* Que fuente toco la ultima vez (~/.cache/labwc-shell/fonts): arrancar sin leer todas las del sistema. Vale mientras no
 * cambien las fuentes ni la configuracion de fontconfig. */
static char *fonts_file(void) {
  return cache_file("fonts");
}
static void fonts_key(char *out, size_t n) {
  static const char *const sys[] = {"/etc/fonts", "/etc/fonts/conf.d", "/etc/fonts/fonts.conf", "/etc/fonts/local.conf", "/var/cache/fontconfig", "/usr/share/fonts", "/usr/local/share/fonts"};
  static const char *const own[] = {".config/fontconfig", ".config/fontconfig/fonts.conf", ".config/fontconfig/conf.d", ".fonts", ".fonts.conf", ".local/share/fonts", ".cache/fontconfig"};
  size_t k = snprintf(out, n, "2 %d", FcGetVersion());
  for (int i = 0; i < 14; i++) {
    struct stat st;
    char *p = i < 7 ? strdup(sys[i]) : path_join(G.home, own[i - 7]);
    bool ok = stat(p, &st) == 0;
    k += snprintf(out + k, n - k, " %lld.%ld", ok ? (long long)st.st_mtim.tv_sec : 0, ok ? st.st_mtim.tv_nsec : 0);
    free(p);
  }
}
static void fonts_save(void) { /* clave, nombre, y una linea "orden indice mtime archivo" por fuente */
  char key[700], *p = fonts_file(), *t = malloc(strlen(p) + 5);
  sprintf(t, "%s.tmp", p);
  fonts_key(key, sizeof key);
  FILE *f = getenv("FONTCONFIG_FILE") || getenv("FONTCONFIG_PATH") ? NULL : fopen(t, "we");
  if (f) {
    fprintf(f, "%s\n%s\n", key, font_name);
    bool ok = nface > 0;
    for (int i = 0; i < nface && face_rank[i] <= 1; i++) {
      FcChar8 *file;
      int idx = 0;
      struct stat st;
      ok &= FcPatternGetString(face[i], FC_FILE, 0, &file) == FcResultMatch && stat((char *)file, &st) == 0;
      if (!ok) break;
      FcPatternGetInteger(face[i], FC_INDEX, 0, &idx);
      fprintf(f, "%d %d %lld %s\n", face_rank[i], idx, (long long)st.st_mtim.tv_sec, (char *)file);
    }
    ok &= fclose(f) == 0;
    if (!ok || rename(t, p)) unlink(t);
  }
  free(t); free(p);
}
static bool fonts_restore(void) {
  char key[700], *p = fonts_file(), *t = getenv("FONTCONFIG_FILE") || getenv("FONTCONFIG_PATH") ? NULL : read_file(p, NULL), *save = NULL;
  free(p);
  if (!t) return false;
  fonts_key(key, sizeof key);
  char *k = strtok_r(t, "\n", &save), *name = strtok_r(NULL, "\n", &save), *l;
  bool ok = k && name && !strcmp(k, key);
  while (ok && (l = strtok_r(NULL, "\n", &save))) {
    int rank, idx, off = 0, cnt;
    long long mt;
    struct stat st;
    ok = sscanf(l, "%d %d %lld %n", &rank, &idx, &mt, &off) == 3 && off && stat(l + off, &st) == 0 && st.st_mtim.tv_sec == mt;
    FcFontSet *fs = ok ? FcFontSetCreate() : NULL;
    ok = fs && FcFileScan(fs, NULL, NULL, NULL, (FcChar8 *)l + off, FcTrue);
    bool got = false;
    for (int i = 0; ok && i < fs->nfont && !got; i++)
      got = FcPatternGetInteger(fs->fonts[i], FC_INDEX, 0, &cnt) == FcResultMatch && cnt == idx && face_add(fs->fonts[i], rank);
    ok = got;
    if (fs) FcFontSetDestroy(fs);
  }
  if (ok) ok = nface > 0 && face_rank[0] == 0 && (known || (known = FcCharSetCreate())) && !cp_missing(0x2026) && mini_apply(NULL, name);
  if (!ok) while (nface) FcPatternDestroy(face[--nface]);
  free(t);
  return ok;
}
static void fonts_load(const char *s) { /* busca en el sistema las letras de s que falten */
  FcConfig *full = FcInitLoadConfigAndFonts();
  if (!full) { mini_off = !mini; return; }
  FcResult r;
  FcPattern *q = font_query(full, "Noto Sans");
  FcFontSet *all = FcFontSort(full, q, FcTrue, NULL, &r);
  if (!known) known = FcCharSetCreate();
  bool ok = known && all && all->nfont > 0;
  bool first = !nface;
  if (ok && first) {
    face_add(all->fonts[0], 0);
    FcPattern *lq = font_query(full, "Noto Sans:weight=light"), *l = FcFontMatch(full, lq, &r); /* reloj del bloqueo */
    FcChar8 *a, *b;
    if (l && FcPatternGetString(l, FC_FILE, 0, &a) == FcResultMatch && FcPatternGetString(all->fonts[0], FC_FILE, 0, &b) == FcResultMatch && strcmp((char *)a, (char *)b)) {
      FcFontSet *sys = FcConfigGetFonts(full, FcSetSystem);
      for (int i = 0; sys && i < sys->nfont; i++) /* el patron original: el de FcFontMatch ya viene mezclado con la busqueda */
        if (FcPatternGetString(sys->fonts[i], FC_FILE, 0, &b) == FcResultMatch && !strcmp((char *)a, (char *)b)) { face_add(sys->fonts[i], 1); break; }
    }
    if (l) FcPatternDestroy(l);
    FcPatternDestroy(lq);
  }
  for (const char *p = s; ok && *p;) {
    uint32_t cp = utf8_next(&p);
    if (cp < 0x80 || !cp_missing(cp)) continue;
    FcCharSet *cs;
    bool any = false;
    for (int i = 1; i < all->nfont; i++) {
      bool col = is_color(all->fonts[i]);
      if ((any && !col) || FcPatternGetCharSet(all->fonts[i], FC_CHARSET, 0, &cs) != FcResultMatch || !FcCharSetHasChar(cs, cp)) continue;
      any = true;
      if (face_add(all->fonts[i], i + 2)) known_add(all, i);
      if (col) break;
    }
    FcCharSetAddChar(known, cp); /* con fuente o sin ella, no se vuelve a buscar */
  }
  if (ok) {
    FcPattern *look = FcFontRenderPrepare(full, q, all->fonts[0]);
    ok = look && mini_apply(look, NULL);
    if (ok && first) fonts_save();
    if (look) FcPatternDestroy(look);
  }
  if (!ok && !mini) mini_off = true;
  if (all) FcFontSetDestroy(all);
  FcPatternDestroy(q);
  FcConfigDestroy(full);
  fonts_reset();
  text_px_reset();
  malloc_trim(0);
}
static void fonts_need(const char *s);
/* soltar las fuentes de respaldo (emoji, simbolos): se vuelven a buscar si hacen falta */
void fonts_shrink(void) {
  if (mini_off || !mini || nface <= 2) return;
  while (nface) FcPatternDestroy(face[--nface]);
  if (known) { FcCharSetDestroy(known); known = NULL; }
  mini = NULL; /* fonts_need arma la nueva desde el cache y suelta esta */
  fonts_reset();
  text_px_reset();
  fonts_need("");
  malloc_trim(0);
}
static void fonts_need(const char *s) { /* antes de medir o dibujar s */
  if (mini_off) return;
  if (!mini && !fonts_restore()) { fonts_load("…"); if (mini_off) return; }
  for (const char *p = s; p && *p;) {
    if (!(*p & 0x80)) { p++; continue; }
    if (cp_missing(utf8_next(&p))) { fonts_load(s); return; }
  }
}
void draw_init(void) {
  fonts_need("");
  fcft_init(FCFT_LOG_COLORIZE_NEVER, false, FCFT_LOG_CLASS_ERROR);
}
static struct fcft_font *font_open(int px, bool light) {
  char name[1024];
  snprintf(name, sizeof name, "%s:pixelsize=%d%s", font_name ? font_name : "Noto Sans", px, light ? ":weight=light" : "");
  const char *names[] = {name};
  return fcft_from_name(1, names, NULL);
}
static struct fcft_font *font(FontKind k, int s) {
  s = CLAMP(s, 1, 4);
  if (!fonts[s - 1]) fonts[s - 1] = font_open((S.font_px ? S.font_px : 13) * s, false);
  return fonts[s - 1];
}
static int width_px(struct fcft_font *f, const char *s, const char *end) {
  int w = 0;
  uint32_t prev = 0;
  while (*s && (!end || s < end)) {
    uint32_t cp = utf8_next(&s);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    if (!g) continue;
    long kx = 0;
    if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) w += kx;
    w += g->advance.x;
    prev = cp;
  }
  return w;
}
int text_width(Ctx *c, FontKind k, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  return f ? (width_px(f, s, NULL) + c->s - 1) / c->s + (k == F_BOLD) : 0;
}
int font_line(Ctx *c, FontKind k) {
  struct fcft_font *f = font(k, c->s);
  return f ? (f->height + c->s - 1) / c->s : 16;
}
static void glyphs(pixman_image_t *img, struct fcft_font *f, int x, int base, const char *s, const char *end, pixman_image_t *src) {
  uint32_t prev = 0;
  while (*s && (!end || s < end)) {
    uint32_t cp = utf8_next(&s);
    if (cp == '\n' || cp == '\t') cp = ' ';
    const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
    if (!g) continue;
    long kx = 0;
    if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) x += kx;
    if (g->is_color_glyph)
      pixman_image_composite32(PIXMAN_OP_OVER, g->pix, NULL, img, 0, 0, 0, 0, x + g->x, base - g->y, g->width, g->height);
    else
      pixman_image_composite32(PIXMAN_OP_OVER, src, g->pix, img, 0, 0, 0, 0, x + g->x, base - g->y, g->width, g->height);
    x += g->advance.x;
    prev = cp;
  }
}
/* un emoji (aunque sean varias letras unidas: banderas, familias, tonos de piel) centrado en su casilla */
static struct { struct fcft_font *f; int px; } emoji_f;
void emoji_font_reset(void) { if (emoji_f.f) fcft_destroy(emoji_f.f); emoji_f.f = NULL; }
void emoji_draw(Ctx *c, int px, int x, int y, int w, int h, uint32_t argb, const char *s) {
  uint32_t cp[16];
  size_t n = 0;
  const struct fcft_glyph *one, *const *g = NULL;
  size_t ng = 0;
  fonts_need(s);
  px *= c->s;
  if (emoji_f.f && emoji_f.px != px) emoji_font_reset();
  if (!emoji_f.f) { emoji_f.f = font_open(px, false); emoji_f.px = px; }
  if (!emoji_f.f) return;
  for (const char *p = s; *p && n < 16;) cp[n++] = utf8_next(&p);
  if (n > 1 && fcft_capabilities() & FCFT_CAPABILITY_GRAPHEME_SHAPING) {
    const struct fcft_grapheme *gr = fcft_rasterize_grapheme_utf32(emoji_f.f, n, cp, FCFT_SUBPIXEL_NONE);
    if (gr) { g = (const struct fcft_glyph *const *)gr->glyphs; ng = gr->count; }
  }
  if (!ng && n && (one = fcft_rasterize_char_utf32(emoji_f.f, cp[0], FCFT_SUBPIXEL_NONE))) { g = &one; ng = 1; }
  if (!ng) return;
  int tw = 0, pen = 0;
  for (size_t i = 0; i < ng; i++) tw += i + 1 < ng ? g[i]->advance.x : g[i]->x + g[i]->width;
  tw -= g[0]->x;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  int X = x * c->s + (w * c->s - tw) / 2 - g[0]->x, Y = y * c->s;
  for (size_t i = 0; i < ng; i++) {
    int gy = Y + (h * c->s - g[i]->height) / 2;
    pixman_image_composite32(PIXMAN_OP_OVER, g[i]->is_color_glyph ? g[i]->pix : src, g[i]->is_color_glyph ? NULL : g[i]->pix, c->img, 0, 0, 0, 0,
                             X + pen + g[i]->x, gy, g[i]->width, g[i]->height);
    pen += g[i]->advance.x;
  }
  pixman_image_unref(src);
}
/* texto centrado verticalmente en [y, y+h); se corta con "…" si pasa de maxw */
int text_draw(Ctx *c, FontKind k, int x, int y, int h, int maxw, uint32_t argb, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  if (!f || !s || !*s) return 0;
  int S = c->s, max = maxw * S, w = width_px(f, s, NULL);
  int base = y * S + (h * S - (f->ascent + f->descent)) / 2 + f->ascent;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  const char *end = NULL;
  bool dots = false;
  if (maxw > 0 && w > max) {
    int ell = width_px(f, "…", NULL);
    const char *last = s;
    uint32_t prev = 0;
    for (int run = 0; *last;) { /* una sola pasada: antes se volvia a medir desde el principio por cada letra */
      const char *q = last;
      uint32_t cp = utf8_next(&q);
      if (cp == '\n' || cp == '\t') cp = ' ';
      const struct fcft_glyph *g = fcft_rasterize_char_utf32(f, cp, FCFT_SUBPIXEL_NONE);
      long kx = 0;
      if (g) { if (prev && fcft_kerning(f, prev, cp, &kx, NULL)) run += kx; run += g->advance.x; prev = cp; }
      if (run + ell > max) break;
      last = q;
    }
    end = last;
    dots = true;
    w = width_px(f, s, end) + ell;
  }
  for (int b = 0; b <= (k == F_BOLD ? S : 0); b += S) { /* negrita: el mismo texto corrido 1 px */
    glyphs(c->img, f, x * S + b, base, s, end, src);
    if (dots) glyphs(c->img, f, x * S + b + width_px(f, s, end), base, "…", NULL, src);
  }
  pixman_image_unref(src);
  return (w + S - 1) / S;
}
/* letra de cualquier tamano (reloj de la pantalla de bloqueo): pocas, y se sueltan al desbloquear */
static struct fcft_font *font_px(int px, bool light) {
  for (int i = 0; i < NBIG; i++) if (big[i].f && big[i].px == px && big[i].light == light) return big[i].f;
  int i = big_next++ % NBIG; /* lleno: se suelta la mas vieja */
  if (big[i].f) fcft_destroy(big[i].f);
  big[i].f = font_open(px, light);
  big[i].px = px; big[i].light = light;
  return big[i].f;
}
int text_px_width(Ctx *c, int px, bool light, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font_px(px * c->s, light);
  return f ? (width_px(f, s, NULL) + c->s - 1) / c->s : 0;
}
int text_px(Ctx *c, int px, bool light, int x, int y, int h, uint32_t argb, const char *s) {
  fonts_need(s);
  struct fcft_font *f = font_px(px * c->s, light);
  if (!f || !s || !*s) return 0;
  int S = c->s, base = y * S + (h * S - (f->ascent + f->descent)) / 2 + f->ascent;
  pixman_color_t col = color(argb);
  pixman_image_t *src = pixman_image_create_solid_fill(&col);
  glyphs(c->img, f, x * S, base, s, NULL, src);
  pixman_image_unref(src);
  return (width_px(f, s, NULL) + S - 1) / S;
}
/* reparte el texto en lineas de ancho maxw; la ultima se queda con el resto */
int text_wrap(Ctx *c, FontKind k, const char *s, int maxw, char **lines, int max) {
  fonts_need(s);
  struct fcft_font *f = font(k, c->s);
  int n = 0, M = maxw * c->s;
  while (f && *s && n < max) {
    if (n == max - 1) { lines[n++] = strndup(s, strcspn(s, "")); break; }
    size_t para = strcspn(s, "\n");
    const char *brk = NULL, *p = s;
    while (p < s + para) {
      const char *q = p;
      while (q < s + para && *q != ' ') q++;
      if (width_px(f, s, q) > M) break;
      brk = q;
      p = q < s + para ? q + 1 : q;
    }
    if (!brk) { /* palabra que no cabe: cortarla por caracteres */
      const char *q = s;
      while (q < s + para) {
        const char *r = q;
        utf8_next(&r);
        if (width_px(f, s, r) > M && q > s) break;
        q = r;
      }
      brk = q;
    }
    if (p >= s + para) brk = s + para;
    lines[n++] = strndup(s, brk - s);
    s = brk;
    while (*s == ' ') s++;
    if (*s == '\n') s++;
  }
  return n;
}

/* ---------- imagenes ---------- */
static pixman_image_t *scaled(pixman_image_t *src, int sw, int sh, int dw, int dh, pixman_format_code_t fmt) {
  pixman_image_t *dst = pixman_image_create_bits(fmt, dw, dh, NULL, 0);
  if (!dst) return NULL;
  double kx = (double)sw / dw, ky = (double)sh / dh;
  pixman_transform_t t;
  pixman_transform_init_scale(&t, pixman_double_to_fixed(kx), pixman_double_to_fixed(ky));
  pixman_image_set_transform(src, &t);
  if (kx > 1 || ky > 1) {
    int n;
    pixman_fixed_t *p = pixman_filter_create_separable_convolution(&n, pixman_double_to_fixed(kx), pixman_double_to_fixed(ky), PIXMAN_KERNEL_BOX,
                                                                   PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, 2, 2);
    pixman_image_set_filter(src, PIXMAN_FILTER_SEPARABLE_CONVOLUTION, p, n);
    free(p);
  } else pixman_image_set_filter(src, PIXMAN_FILTER_BILINEAR, NULL, 0);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, dst, 0, 0, 0, 0, 0, 0, dw, dh);
  return dst;
}
/* RGBA (sin premultiplicar) -> pixman ARGB premultiplicado, escalado a px x px centrado */
static pixman_image_t *jpeg_icon(const char *path, const uint8_t *buf, size_t len, int px);
static pixman_image_t *from_rgba(uint8_t *rgba, int w, int h, int px) {
  uint32_t *d = (uint32_t *)rgba;
  for (int i = 0; i < w * h; i++) {
    uint8_t *p = rgba + i * 4;
    uint32_t a = p[3];
    d[i] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | (p[2] * a / 255);
  }
  pixman_image_t *src = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, d, w * 4);
  int dw = px, dh = px;
  if (w > h) dh = MAX(1, px * h / w); else dw = MAX(1, px * w / h);
  pixman_image_t *tmp = (w == dw && h == dh) ? (pixman_image_ref(src), src) : scaled(src, w, h, dw, dh, PIXMAN_a8r8g8b8);
  pixman_image_unref(src);
  pixman_image_t *out = pixman_image_create_bits(PIXMAN_a8r8g8b8, px, px, NULL, 0);
  if (tmp) {
    pixman_image_set_transform(tmp, NULL);
    pixman_image_composite32(PIXMAN_OP_SRC, tmp, NULL, out, 0, 0, 0, 0, (px - dw) / 2, (px - dh) / 2, dw, dh);
    pixman_image_unref(tmp);
  }
  return out;
}
static pixman_image_t *load_svg(const char *path, int px) {
  NSVGimage *img = nsvgParseFromFile(path, "px", 96.0f);
  if (!img) return NULL;
  pixman_image_t *out = NULL;
  if (img->width > 0 && img->height > 0) {
    float k = px / MAX(img->width, img->height);
    int w = MAX(1, (int)(img->width * k + .5f)), h = MAX(1, (int)(img->height * k + .5f));
    uint8_t *rgba = calloc((size_t)w * h, 4);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    nsvgRasterize(r, img, 0, 0, k, rgba, w, h, w * 4);
    nsvgDeleteRasterizer(r);
    out = from_rgba(rgba, w, h, px);
    free(rgba);
  }
  nsvgDelete(img);
  return out;
}
/* icono de linea: trazos SVG en un cuadro de 20x20, de un color */
void icon_stroke(Ctx *c, const char *body, int x, int y, int px, uint32_t argb) {
  char svg[900];
  snprintf(svg, sizeof svg, "<svg width='20' height='20' fill='none' stroke='#%06x' stroke-width='1.1' stroke-linecap='round' stroke-linejoin='round'>%s</svg>", argb & 0xffffff, body);
  NSVGimage *img = nsvgParse(svg, "px", 96);
  NSVGrasterizer *r = nsvgCreateRasterizer();
  int n = px * c->s;
  uint8_t *rgba = calloc((size_t)n * n, 4);
  if (img && r && rgba) {
    nsvgRasterize(r, img, 0, 0, n / 20.0f, rgba, n, n, n * 4);
    pixman_image_t *im = from_rgba(rgba, n, n, n);
    if (im) { pixman_image_composite32(PIXMAN_OP_OVER, im, NULL, c->img, 0, 0, 0, 0, x * c->s, y * c->s, n, n); pixman_image_unref(im); }
  }
  free(rgba);
  if (r) nsvgDeleteRasterizer(r);
  if (img) nsvgDelete(img);
}
pixman_image_t *icon_load_file(const char *path, int px) {
  if (!path || px <= 0 || px > 4096) return NULL;
  size_t n = strlen(path);
  if (n > 4 && !strcasecmp(path + n - 4, ".svg")) return load_svg(path, px);
  if ((n > 4 && !strcasecmp(path + n - 4, ".jpg")) || (n > 5 && !strcasecmp(path + n - 5, ".jpeg"))) { pixman_image_t *j = jpeg_icon(path, NULL, 0, px); if (j) return j; }
  int w, h, ch;
  if (!stbi_info(path, &w, &h, &ch) || (int64_t)w * h > 9000000) return NULL;
  uint8_t *rgba = stbi_load(path, &w, &h, &ch, 4);
  if (!rgba) return NULL;
  pixman_image_t *out = from_rgba(rgba, w, h, px);
  stbi_image_free(rgba);
  return out;
}
pixman_image_t *icon_from_argb(int w, int h, const uint8_t *data, bool be, int px) {
  if (!data || w <= 0 || h <= 0 || (int64_t)w * h > 9000000) return NULL;
  uint8_t *rgba = malloc((size_t)w * h * 4);
  if (!rgba) return NULL;
  for (int i = 0; i < w * h; i++) {
    const uint8_t *s = data + i * 4;
    uint8_t *d = rgba + i * 4;
    if (be) { d[0] = s[1]; d[1] = s[2]; d[2] = s[3]; d[3] = s[0]; }
    else { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; }
  }
  pixman_image_t *out = from_rgba(rgba, w, h, px);
  free(rgba);
  return out;
}
/* JPEG con libjpeg-turbo: se decodifica ya reducido (1/2, 1/4, 1/8) a lo que pide la pantalla.
 * Una foto 4K para una pantalla 1080p ocupa 4 veces menos memoria y CPU al abrirla. */
struct jerr { struct jpeg_error_mgr m; jmp_buf jb; };
static void jexit(j_common_ptr c) { longjmp(((struct jerr *)c->err)->jb, 1); }
/* libjpeg se abre solo mientras decodifica y se suelta despues: no ocupa memoria el resto del tiempo */
static struct {
  typeof(jpeg_std_error) *std_error; typeof(jpeg_CreateDecompress) *create; typeof(jpeg_stdio_src) *stdio_src;
  typeof(jpeg_mem_src) *mem_src; typeof(jpeg_read_header) *read_header; typeof(jpeg_start_decompress) *start;
  typeof(jpeg_read_scanlines) *read_scanlines; typeof(jpeg_finish_decompress) *finish; typeof(jpeg_destroy_decompress) *destroy;
} J;
static uint32_t *load_jpeg_lib(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph);
static void *jpeg_open(void) {
  void *h = dlopen(JPEG_LIB_VERSION >= 80 ? "libjpeg.so.8" : JPEG_LIB_VERSION >= 70 ? "libjpeg.so.7" : "libjpeg.so.62", RTLD_NOW | RTLD_LOCAL);
  if (!h) return NULL;
  void **f = (void **)&J;
  const char *n[] = {"jpeg_std_error", "jpeg_CreateDecompress", "jpeg_stdio_src", "jpeg_mem_src", "jpeg_read_header",
                     "jpeg_start_decompress", "jpeg_read_scanlines", "jpeg_finish_decompress", "jpeg_destroy_decompress"};
  for (size_t i = 0; i < sizeof n / sizeof *n; i++)
    if (!(f[i] = dlsym(h, n[i]))) { dlclose(h); return NULL; }
  return h;
}
static uint32_t *load_jpeg_src(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph) {
  if (!path && (!buf || len < 4 || buf[0] != 0xff || buf[1] != 0xd8)) return NULL;
  void *lib = jpeg_open();
  if (!lib) return NULL;
  uint32_t *r = load_jpeg_lib(path, buf, len, W, H, pw, ph);
  dlclose(lib);
  return r;
}
static uint32_t *load_jpeg_lib(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph) {
  FILE *f = path ? fopen(path, "rbe") : NULL;
  if (path && !f) return NULL;
  struct jpeg_decompress_struct c;
  struct jerr e;
  uint32_t *volatile px = NULL;
  c.err = J.std_error(&e.m);
  e.m.error_exit = jexit;
  if (setjmp(e.jb)) { J.destroy(&c); if (f) fclose(f); free(px); return NULL; }
  J.create(&c, JPEG_LIB_VERSION, sizeof c);
  if (f) J.stdio_src(&c, f);
  else J.mem_src(&c, buf, len);
  if (J.read_header(&c, TRUE) != JPEG_HEADER_OK) longjmp(e.jb, 1);
  double k = MAX((double)W / c.image_width, (double)H / c.image_height); /* cuanto se reduce para cubrir */
  int den = 1;
  while (den < 8 && k * den * 2 <= 1) den *= 2; /* sin quedar mas chica que la pantalla */
  c.scale_num = 1; c.scale_denom = den;
  c.out_color_space = JCS_EXT_BGRX; /* = x8r8g8b8 en memoria: directo para pixman */
  c.dct_method = JDCT_ISLOW;
  if ((uint64_t)c.image_width * c.image_height > 128000000 ||
      (uint64_t)((c.image_width + den - 1) / den) * ((c.image_height + den - 1) / den) > 36000000) longjmp(e.jb, 1);
  J.start(&c);
  int w = c.output_width, h = c.output_height;
  px = malloc((size_t)w * h * 4);
  if (!px) longjmp(e.jb, 1);
  while (c.output_scanline < c.output_height) {
    JSAMPROW row = (JSAMPROW)(px + (size_t)c.output_scanline * w);
    J.read_scanlines(&c, &row, 1);
  }
  J.finish(&c);
  J.destroy(&c);
  if (f) fclose(f);
  *pw = w; *ph = h;
  return px;
}
static uint32_t *load_jpeg(const char *path, int W, int H, int *pw, int *ph) { return load_jpeg_src(path, NULL, 0, W, H, pw, ph); }
/* icono o miniatura JPEG: x8r8g8b8 -> los bytes RGBA que espera from_rgba */
static pixman_image_t *jpeg_icon(const char *path, const uint8_t *buf, size_t len, int px) {
  int w, h;
  uint32_t *d = load_jpeg_src(path, buf, len, px, px, &w, &h);
  if (!d) return NULL;
  uint8_t *b = (uint8_t *)d;
  for (int i = 0; i < w * h; i++) { uint32_t v = d[i]; b[i * 4] = v >> 16; b[i * 4 + 1] = v >> 8; b[i * 4 + 2] = v; b[i * 4 + 3] = 255; }
  pixman_image_t *out = from_rgba(b, w, h, px);
  free(d);
  return out;
}
bool image_cover(const char *path, pixman_image_t *dst) {
  int w, h, ch, W = pixman_image_get_width(dst), H = pixman_image_get_height(dst);
  uint32_t *d = load_jpeg(path, W, H, &w, &h);
  if (!d) {
    if (!stbi_info(path, &w, &h, &ch) || (int64_t)w * h > 36000000) return false;
    uint8_t *rgb = stbi_load(path, &w, &h, &ch, 4);
    if (!rgb) return false;
    d = (uint32_t *)rgb;
    for (int i = 0; i < w * h; i++) {
      uint8_t *p = rgb + i * 4;
      d[i] = 0xff000000u | p[0] << 16 | p[1] << 8 | p[2];
    }
  }
  pixman_image_t *src = pixman_image_create_bits(PIXMAN_x8r8g8b8, w, h, d, w * 4);
  double k = MAX((double)W / w, (double)H / h); /* cubrir la pantalla recortando */
  pixman_transform_t t;
  pixman_transform_init_scale(&t, pixman_double_to_fixed(1 / k), pixman_double_to_fixed(1 / k));
  pixman_image_set_transform(src, &t);
  if (k < 1) {
    int n;
    pixman_fixed_t *p = pixman_filter_create_separable_convolution(&n, pixman_double_to_fixed(1 / k), pixman_double_to_fixed(1 / k), PIXMAN_KERNEL_BOX,
                                                                   PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, 1, 1);
    pixman_image_set_filter(src, PIXMAN_FILTER_SEPARABLE_CONVOLUTION, p, n);
    free(p);
  } else pixman_image_set_filter(src, PIXMAN_FILTER_BILINEAR, NULL, 0);
  int ox = (int)((w * k - W) / 2), oy = (int)((h * k - H) / 2);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, dst, ox, oy, 0, 0, 0, 0, W, H);
  pixman_image_unref(src);
  free(d); /* stbi_image_free es free */
  return true;
}
void icon_draw(Ctx *c, pixman_image_t *img, int x, int y, int size) {
  if (!img) return;
  int S = c->s;
  pixman_image_composite32(PIXMAN_OP_OVER, img, NULL, c->img, 0, 0, 0, 0, x * S, y * S, size * S, size * S);
}

/* ---------- tema de iconos ---------- */
typedef struct { char *path; int size, min, max, scale, thr; char type; } IDir;
typedef struct Theme {
  char *name;
  char **bases;
  int nbases;
  IDir *dirs;
  int ndirs;
  char **inherits;
  int ninherits;
} Theme;
static char **icon_bases;
static int nicon_bases;
static Theme *themes[16];
static int nthemes;

static void add_base(const char *p) {
  struct stat st;
  if (stat(p, &st) || !S_ISDIR(st.st_mode)) return;
  icon_bases = realloc(icon_bases, sizeof(char *) * (nicon_bases + 1));
  icon_bases[nicon_bases++] = strdup(p);
}
static void init_bases(void) {
  if (icon_bases) return;
  char *p = path_join(G.home, ".icons");
  add_base(p); free(p);
  const char *dh = getenv("XDG_DATA_HOME");
  p = dh && *dh ? path_join(dh, "icons") : path_join(G.home, ".local/share/icons");
  add_base(p); free(p);
  const char *dd = getenv("XDG_DATA_DIRS");
  char *dirs = strdup(dd && *dd ? dd : "/usr/local/share:/usr/share"), *save, *t;
  for (t = strtok_r(dirs, ":", &save); t; t = strtok_r(NULL, ":", &save)) { p = path_join(t, "icons"); add_base(p); free(p); }
  free(dirs);
  add_base("/var/lib/flatpak/exports/share/icons");
}
static char *ini_get(const char *text, const char *section, const char *key) {
  const char *p = text;
  bool in = false;
  size_t kl = strlen(key);
  while (*p) {
    const char *e = p + strcspn(p, "\n");
    if (*p == '[') in = (size_t)(e - p) >= strlen(section) + 2 && !strncmp(p + 1, section, strlen(section)) && p[1 + strlen(section)] == ']';
    else if (in && !strncmp(p, key, kl)) {
      const char *q = p + kl;
      while (*q == ' ') q++;
      if (*q == '=') {
        q++;
        while (*q == ' ') q++;
        return strndup(q, e - q);
      }
    }
    p = *e ? e + 1 : e;
  }
  return NULL;
}
static Theme *theme_load(const char *name) {
  for (int i = 0; i < nthemes; i++) if (!strcmp(themes[i]->name, name)) return themes[i];
  if (nthemes >= 16) return NULL;
  init_bases();
  Theme *t = calloc(1, sizeof *t);
  t->name = strdup(name);
  char *index = NULL;
  for (int i = 0; i < nicon_bases; i++) {
    char *d = path_join(icon_bases[i], name);
    struct stat st;
    if (!stat(d, &st) && S_ISDIR(st.st_mode)) {
      t->bases = realloc(t->bases, sizeof(char *) * (t->nbases + 1));
      t->bases[t->nbases++] = d;
      if (!index) { char *ip = path_join(d, "index.theme"); index = read_file(ip, NULL); free(ip); }
    } else free(d);
  }
  if (index) {
    char *dl = ini_get(index, "Icon Theme", "Directories"), *sl = ini_get(index, "Icon Theme", "ScaledDirectories");
    char *all = NULL;
    if (asprintf(&all, "%s,%s", dl ? dl : "", sl ? sl : "") < 0) all = NULL;
    char *save, *tok;
    int cap = 0;
    for (tok = all ? strtok_r(all, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save)) {
      if (t->ndirs == cap) t->dirs = realloc(t->dirs, sizeof(IDir) * (cap += 64));
      t->dirs[t->ndirs++] = (IDir){strdup(tok), 0, 0, 0, 1, 2, 'T'};
    }
    /* una sola pasada: hicolor trae cientos de carpetas, y buscar cada dato desde el principio costaba ~180 ms */
    IDir *d = NULL;
    int at = 0;
    for (const char *l = index; *l; l += strcspn(l, "\n"), l += *l == '\n') {
      if (*l == '[') { /* casi siempre vienen en el mismo orden que la lista */
        size_t n = strcspn(++l, "]\n");
        d = NULL;
        for (int k = 0; k < t->ndirs && !d; k++) {
          IDir *q = &t->dirs[(at + k) % t->ndirs];
          if (!strncmp(q->path, l, n) && !q->path[n]) { d = q; at = (at + k + 1) % t->ndirs; }
        }
        continue;
      }
      size_t kn = strcspn(l, " =\n");
      const char *v = l + kn + strspn(l + kn, " =");
      if (!d) continue;
#define KEY(k) (kn == sizeof k - 1 && !strncmp(l, k, kn))
      if (KEY("Size")) d->size = atoi(v);
      else if (KEY("Scale")) d->scale = atoi(v);
      else if (KEY("Type")) d->type = *v;
      else if (KEY("MinSize")) d->min = atoi(v);
      else if (KEY("MaxSize")) d->max = atoi(v);
      else if (KEY("Threshold")) d->thr = atoi(v);
#undef KEY
    }
    int kept = 0;
    for (int i = 0; i < t->ndirs; i++) {
      IDir q = t->dirs[i];
      if (!q.size) { free(q.path); continue; }
      if (!q.min) q.min = q.size;
      if (!q.max) q.max = q.size;
      t->dirs[kept++] = q;
    }
    t->ndirs = kept;
    free(all); free(dl); free(sl);
    char *inh = ini_get(index, "Icon Theme", "Inherits");
    for (tok = inh ? strtok_r(inh, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save)) {
      t->inherits = realloc(t->inherits, sizeof(char *) * (t->ninherits + 1));
      t->inherits[t->ninherits++] = strdup(tok);
    }
    free(inh);
    free(index);
  }
  themes[nthemes++] = t;
  return t;
}
static int dir_dist(IDir *d, int size) {
  int s = size; /* tamano logico ya multiplicado; las carpetas @2x cuentan doble */
  int lo = d->min * d->scale, hi = d->max * d->scale, sz = d->size * d->scale;
  if (d->type == 'F') return abs(sz - s);
  if (d->type == 'S') return s < lo ? lo - s : s > hi ? s - hi : 0;
  return s < sz - d->thr ? sz - d->thr - s : s > sz + d->thr ? s - sz - d->thr : 0;
}
static char *exists(const char *base, const char *dir, const char *name) {
  static const char *EXT[] = {".svg", ".png"};
  char p[1024];
  for (int e = 0; e < 2; e++) {
    snprintf(p, sizeof p, "%s/%s/%s%s", base, dir, name, EXT[e]);
    if (!access(p, R_OK)) return strdup(p);
  }
  return NULL;
}
static int *dsort_d; /* para ordenar carpetas por cercania al tamano pedido */
static int cmp_dist(const void *a, const void *b) { return dsort_d[*(const int *)a] - dsort_d[*(const int *)b]; }
static char *theme_find(Theme *t, const char *name, int px, int depth) {
  if (!t || depth > 6) return NULL;
  char *best = NULL;
  /* carpetas de la mas cercana al tamano a la mas lejana: la primera que tenga el icono gana
   * (antes se miraban todas; con temas grandes eran cientos de accesos al disco por icono) */
  int *ord = malloc(MAX(1, t->ndirs) * sizeof *ord), *dist = malloc(MAX(1, t->ndirs) * sizeof *dist);
  for (int i = 0; i < t->ndirs; i++) { ord[i] = i; dist[i] = dir_dist(&t->dirs[i], px); }
  dsort_d = dist;
  qsort(ord, t->ndirs, sizeof *ord, cmp_dist);
  for (int k = 0; k < t->ndirs && !best; k++)
    for (int b = 0; b < t->nbases && !best; b++) best = exists(t->bases[b], t->dirs[ord[k]].path, name);
  free(ord); free(dist);
  if (best) return best;
  for (int i = 0; i < t->ninherits; i++)
    if ((best = theme_find(theme_load(t->inherits[i]), name, px, depth + 1))) return best;
  return NULL;
}
static char *name;
static char *user_theme(void) {
  if (name) return name;
  char *p = path_join(G.cfg, "settings.ini"), *s = read_file(p, NULL); /* el de labwc-settings primero */
  free(p);
  name = s ? ini_get(s, "appearance", "icon_theme") : NULL;
  free(s);
  if (!name) {
    p = path_join(G.home, ".config/gtk-3.0/settings.ini");
    s = read_file(p, NULL);
    free(p);
    name = s ? ini_get(s, "Settings", "gtk-icon-theme-name") : NULL;
    free(s);
  }
  if (!name) name = strdup("Papirus-Dark");
  return name;
}
static char *search_dir(const char *dir, const char *name, int depth) {
  char *f = exists(dir, ".", name);
  if (f || depth > 3) return f;
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && !f && (e = readdir(d))) {
    if (e->d_name[0] == '.' || e->d_type != DT_DIR) continue;
    char *sub = path_join(dir, e->d_name);
    f = search_dir(sub, name, depth + 1);
    free(sub);
  }
  if (d) closedir(d);
  return f;
}
static char *icon_path(const char *name, int px, const char *extra) {
  char *f = NULL;
  if (extra && *extra) f = search_dir(extra, name, 0);
  if (!f) f = theme_find(theme_load(user_theme()), name, px, 0);
  if (!f) f = theme_find(theme_load("hicolor"), name, px, 0);
  if (!f) f = theme_find(theme_load("Adwaita"), name, px, 0);
  if (!f) f = exists("/usr/share/pixmaps", ".", name);
  if (!f && strchr(name, '-') && !strstr(name, "-symbolic")) { /* "audio-volume-high-x" -> "audio-volume-high" */
    char *n = strdup(name);
    *strrchr(n, '-') = 0;
    f = icon_path(n, px, extra);
    free(n);
  }
  return f;
}
typedef struct ICache { struct ICache *next; char *key; pixman_image_t *img; } ICache;
enum { ICON_BUCKETS = 128 };
static ICache *icache[ICON_BUCKETS];
/* donde quedo cada icono (tema|nombre|tamano -> archivo) en ~/.cache: abrir el Inicio otra vez no busca nada.
 * Se lee al primer icono y se suelta con lo demas; no ocupa memoria con todo cerrado. */
static char *paths, *paths_file;
static bool paths_read;
static char *path_cached(const char *key) {
  if (!paths_read) {
    paths_read = true;
    paths_file = cache_file("icon-paths");
    paths = read_file(paths_file, NULL);
  }
  size_t kl = strlen(key);
  for (const char *p = paths; p && *p;) {
    const char *e = p + strcspn(p, "\n");
    if ((size_t)(e - p) > kl && p[kl] == '\t' && !strncmp(p, key, kl)) {
      char *f = strndup(p + kl + 1, e - p - kl - 1);
      if (!strcmp(f, "-") || !access(f, R_OK)) return f; /* "-": no existe en ningun tema */
      free(f);
      return NULL; /* el archivo ya no esta: buscar de nuevo */
    }
    p = *e ? e + 1 : e;
  }
  return NULL;
}
static void path_remember(const char *key, const char *f) {
  FILE *o = paths_file ? fopen(paths_file, "ae") : NULL;
  if (o) { fprintf(o, "%s\t%s\n", key, f ? f : "-"); fclose(o); }
}
void icons_reset(void) { /* otro tema de iconos: olvidar lo cargado */
  for (int i = 0; i < ICON_BUCKETS; i++) while (icache[i]) {
    ICache *c = icache[i];
    icache[i] = c->next;
    if (c->img) pixman_image_unref(c->img);
    free(c->key);
    free(c);
  }
  free(name);
  name = NULL;
  free(paths); paths = NULL;
  free(paths_file); paths_file = NULL;
  paths_read = false;
}
pixman_image_t *icon_get(const char *name, int px, const char *extra) {
  if (!name || !*name) return NULL;
  char key[600];
  if (strpbrk(name, "\r\n\t") || snprintf(key, sizeof key, "%s|%d|%s", name, px, extra ? extra : "") >= (int)sizeof key) return NULL;
  unsigned hash = 0;
  for (const unsigned char *k = (const unsigned char *)key; *k; k++) hash = hash * 31 + *k;
  ICache **bucket = &icache[hash % ICON_BUCKETS];
  for (ICache *c = *bucket; c; c = c->next) if (!strcmp(c->key, key)) return c->img;
  pixman_image_t *img = NULL;
  if (*name == '/') img = icon_load_file(name, px);
  else {
    char *f = NULL, pk[700];
    if (!extra || !*extra) {
      snprintf(pk, sizeof pk, "%s|%s|%d", user_theme(), name, px);
      if ((f = path_cached(pk)) && !strcmp(f, "-")) { free(f); f = NULL; goto done; }
    }
    if (!f) {
      f = icon_path(name, px, extra);
      if (!extra || !*extra) path_remember(pk, f);
    }
    if (f) img = icon_load_file(f, px);
  done:
    if (img && strstr(name, "-symbolic")) { /* los simbolicos se pintan del color del texto */
      uint32_t *d = pixman_image_get_data(img);
      for (int i = 0; i < px * px; i++) {
        uint32_t a = d[i] >> 24;
        d[i] = a << 24 | (0xe6 * a / 255) << 16 | (0xe6 * a / 255) << 8 | (0xe6 * a / 255);
      }
    }
    free(f);
  }
  ICache *c = calloc(1, sizeof *c);
  c->key = strdup(key); c->img = img; c->next = *bucket; *bucket = c;
  return img;
}

/* ---------- miniaturas de archivos (escritorio) ----------
 * Primero la que ya hizo el gestor de archivos (~/.cache/thumbnails, estandar freedesktop: md5 de la URI).
 * Si no hay: JPG se decodifica a 1/8 con libjpeg; PNG/GIF/BMP solo si no es enorme. Videos y PDF solo de esa cache.
 * No se escribe nada: se queda en la cache de iconos en memoria (unos KB por archivo). */
static void md5(const uint8_t *m, size_t len, uint8_t out[16]) {
  static const uint32_t K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  static const uint8_t R[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  size_t n = ((len + 8) / 64 + 1) * 64;
  uint8_t *b = calloc(n, 1);
  if (!b) { memset(out, 0, 16); return; }
  memcpy(b, m, len);
  b[len] = 0x80;
  uint64_t bits = (uint64_t)len * 8;
  for (int i = 0; i < 8; i++) b[n - 8 + i] = bits >> (8 * i);
  for (size_t o = 0; o < n; o += 64) {
    uint32_t w[16], a = h[0], bb = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 16; i++) w[i] = b[o + i * 4] | b[o + i * 4 + 1] << 8 | b[o + i * 4 + 2] << 16 | (uint32_t)b[o + i * 4 + 3] << 24;
    for (int i = 0; i < 64; i++) {
      uint32_t f; int g;
      if (i < 16) { f = (bb & c) | (~bb & d); g = i; }
      else if (i < 32) { f = (d & bb) | (~d & c); g = (5 * i + 1) & 15; }
      else if (i < 48) { f = bb ^ c ^ d; g = (3 * i + 5) & 15; }
      else { f = c ^ (bb | ~d); g = (7 * i) & 15; }
      uint32_t t = d, x = a + f + K[i] + w[g];
      int r = R[(i >> 4) * 4 + (i & 3)];
      d = c; c = bb; bb = bb + (x << r | x >> (32 - r)); a = t;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d;
  }
  free(b);
  for (int i = 0; i < 16; i++) out[i] = h[i / 4] >> (8 * (i % 4));
}
static pixman_image_t *thumb_load(const char *path, int px, time_t mt) {
  char uri[4200], *u = uri, tp[4400];
  u += sprintf(u, "file://");
  for (const unsigned char *c = (const unsigned char *)path; *c && u < uri + sizeof uri - 4; c++) /* como g_filename_to_uri */
    if (isalnum(*c) || strchr("-_.!~*'()/:@&=+$,", *c)) *u++ = *c; else u += sprintf(u, "%%%02X", *c);
  *u = 0;
  uint8_t d[16];
  md5((const uint8_t *)uri, strlen(uri), d);
  char hex[33];
  for (int i = 0; i < 16; i++) sprintf(hex + i * 2, "%02x", d[i]);
  const char *xc = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  const char *dirs[2] = {px <= 128 ? "normal" : "large", px <= 128 ? "large" : "normal"};
  for (int i = 0; i < 2; i++) {
    if (xc && *xc) snprintf(tp, sizeof tp, "%s/thumbnails/%s/%s.png", xc, dirs[i], hex);
    else snprintf(tp, sizeof tp, "%s/.cache/thumbnails/%s/%s.png", home ? home : "", dirs[i], hex);
    struct stat ts;
    if (stat(tp, &ts) == 0 && ts.st_mtime >= mt) { pixman_image_t *img = icon_load_file(tp, px); if (img) return img; }
  }
  const char *e = strrchr(path, '.');
  if (!e) return NULL;
  if (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg") || !strcasecmp(e, ".jpe")) return jpeg_icon(path, NULL, 0, px);
  if (strcasecmp(e, ".png") && strcasecmp(e, ".gif") && strcasecmp(e, ".bmp")) return NULL;
  return icon_load_file(path, px);
}
pixman_image_t *thumb_create(const char *path, int px) {
  struct stat st;
  if (!path || stat(path, &st) < 0 || !S_ISREG(st.st_mode)) return NULL;
  pixman_image_t *img = thumb_load(path, px, st.st_mtime);
  if (img && pixman_image_get_format(img) == PIXMAN_a8r8g8b8) { /* foto opaca: un marco fino y oscuro, que no se pierda en fondos claros */
    uint32_t *d = pixman_image_get_data(img);
    int w = pixman_image_get_width(img), h = pixman_image_get_height(img), st4 = pixman_image_get_stride(img) / 4, x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        if (d[y * st4 + x] >> 24) { x0 = MIN(x0, x); x1 = MAX(x1, x); y0 = MIN(y0, y); y1 = MAX(y1, y); }
    if (x1 > x0 + 2 && y1 > y0 + 2 && (d[y0 * st4 + x0] >> 24) == 255 && (d[y1 * st4 + x1] >> 24) == 255)
      for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
          if (x == x0 || x == x1 || y == y0 || y == y1) {
            uint32_t q = d[y * st4 + x];
            d[y * st4 + x] = 0xff000000u | ((q >> 16 & 0xff) * 2 / 5) << 16 | ((q >> 8 & 0xff) * 2 / 5) << 8 | (q & 0xff) * 2 / 5;
          }
  }
  return img;
}

/* Logo del boton de Inicio: sin los margenes transparentes y con su propia
   proporcion (alto px, ancho hasta maxw), para que el boton mida lo que mide
   el logo. Solo se guarda uno. */
pixman_image_t *logo_get(const char *name, int px, int maxw) {
  static pixman_image_t *img;
  static char key[600];
  char k[600];
  snprintf(k, sizeof k, "%s|%d|%d", name ? name : "", px, maxw);
  if (*key && !strcmp(k, key)) return img;
  if (img) pixman_image_unref(img);
  img = NULL;
  snprintf(key, sizeof key, "%s", k);
  if (!name || !*name || px < 1) return NULL;
  enum { B = 256 }; /* se carga grande y luego se reduce: nitido aunque tenga margenes */
  char *f = *name == '/' ? strdup(name) : icon_path(name, B, NULL);
  pixman_image_t *big = f ? icon_load_file(f, B) : NULL;
  free(f);
  if (!big) return NULL;
  uint32_t *d = pixman_image_get_data(big);
  int x0 = B, y0 = B, x1 = -1, y1 = -1;
  for (int y = 0; y < B; y++)
    for (int x = 0; x < B; x++)
      if ((d[y * B + x] >> 24) > 8) {
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
      }
  if (x1 >= 0) {
    int w = x1 - x0 + 1, h = y1 - y0 + 1, dh = px, dw = MAX(1, px * w / h);
    if (dw > maxw) { dw = maxw; dh = MAX(1, maxw * h / w); }
    pixman_image_t *sub = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, d + y0 * B + x0, B * 4);
    img = scaled(sub, w, h, dw, dh, PIXMAN_a8r8g8b8);
    pixman_image_unref(sub);
    if (img && strstr(name, "-symbolic")) { /* del color del texto, como en icon_get */
      uint32_t *o = pixman_image_get_data(img);
      for (int i = 0; i < dw * dh; i++) {
        uint32_t a = o[i] >> 24;
        o[i] = a << 24 | (0xe6 * a / 255) << 16 | (0xe6 * a / 255) << 8 | (0xe6 * a / 255);
      }
    }
  }
  pixman_image_unref(big);
  return img;
}

/* ---------- archivos .desktop ---------- */
static char *desktop_file(const char *id) {
  static const char *const SYS[] = {"/usr/local/share/applications", "/usr/share/applications", "/var/lib/flatpak/exports/share/applications", NULL};
  char *user = path_join(G.home, ".local/share/applications"), *f = NULL, p[1024];
  const char *dirs[8] = {user};
  int n = 1;
  for (int i = 0; SYS[i]; i++) dirs[n++] = SYS[i];
  for (int i = 0; i < n && !f; i++) {
    snprintf(p, sizeof p, "%s/%s.desktop", dirs[i], id);
    if (!access(p, R_OK)) f = strdup(p);
  }
  for (int i = 0; i < n && !f; i++) { /* StartupWMClass=id */
    DIR *d = opendir(dirs[i]);
    struct dirent *e;
    while (d && !f && (e = readdir(d))) {
      if (!strstr(e->d_name, ".desktop")) continue;
      snprintf(p, sizeof p, "%s/%s", dirs[i], e->d_name);
      char *s = read_file(p, NULL), *w = s ? ini_get(s, "Desktop Entry", "StartupWMClass") : NULL;
      if (w && !strcasecmp(w, id)) f = strdup(p);
      free(w); free(s);
    }
    if (d) closedir(d);
  }
  free(user);
  return f;
}
typedef struct DCache { struct DCache *next; char *id, *file; } DCache;
static DCache *dcache;
/* lector unico de archivos .desktop (menu Inicio, iconos del escritorio, "Abrir con"): solo [Desktop Entry];
 * el nombre ya viene traducido (Name[es_MX], luego Name[es], luego Name) */
bool dentry_read(const char *path, const char *lang, const char *lang2, DEntry *e) {
  memset(e, 0, sizeof *e);
  FILE *f = fopen(path, "re");
  if (!f) return false;
  char line[1024], *name = NULL, *l1 = NULL, *l2 = NULL, lk[48];
  bool in = false;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] == '[') { if (in) break; in = !strcmp(line, "[Desktop Entry]"); continue; }
    char *eq = in ? strchr(line, '=') : NULL;
    if (!eq) continue;
    *eq = 0;
    char *k = line, *v = eq + 1, **dst = NULL;
    while (*v == ' ') v++;
    for (char *t = eq - 1; t >= k && *t == ' '; t--) *t = 0;
    if (!strcmp(k, "Name")) dst = &name;
    else if (lang && *lang && (snprintf(lk, sizeof lk, "Name[%s]", lang), !strcmp(k, lk))) dst = &l1;
    else if (lang2 && *lang2 && (snprintf(lk, sizeof lk, "Name[%s]", lang2), !strcmp(k, lk))) dst = &l2;
    else if (!strcmp(k, "GenericName")) dst = &e->generic;
    else if (!strcmp(k, "Exec")) dst = &e->exec;
    else if (!strcmp(k, "Icon")) dst = &e->icon;
    else if (!strcmp(k, "Keywords")) dst = &e->keywords;
    else if (!strcmp(k, "OnlyShowIn")) dst = &e->only;
    else if (!strcmp(k, "NotShowIn")) dst = &e->not;
    else if (!strcmp(k, "URL")) dst = &e->url;
    else if (!strcmp(k, "Type")) { e->app = !strcmp(v, "Application"); e->link = !strcmp(v, "Link"); }
    else if (!strcmp(k, "NoDisplay")) e->nodisplay = !strcmp(v, "true");
    else if (!strcmp(k, "Hidden")) e->hidden = !strcmp(v, "true");
    else if (!strcmp(k, "Terminal")) e->term = !strcmp(v, "true");
    if (dst) { free(*dst); *dst = strdup(v); }
  }
  fclose(f);
  e->name = l1 ? l1 : l2 ? l2 : name;
  if (e->name != l1) free(l1);
  if (e->name != l2) free(l2);
  if (e->name != name) free(name);
  return true;
}
void dentry_free(DEntry *e) {
  free(e->name); free(e->generic); free(e->exec); free(e->icon); free(e->keywords); free(e->only); free(e->not); free(e->url);
  memset(e, 0, sizeof *e);
}
char *desktop_lookup(const char *app_id, const char *key) {
  if (!app_id || !*app_id) return NULL;
  DCache *c;
  for (c = dcache; c && strcmp(c->id, app_id); c = c->next);
  if (!c) {
    c = calloc(1, sizeof *c);
    c->id = strdup(app_id);
    c->file = desktop_file(app_id);
    if (!c->file) {
      char *low = strdup(app_id);
      for (char *q = low; *q; q++) *q = tolower((unsigned char)*q);
      c->file = desktop_file(low);
      free(low);
    }
    c->next = dcache; dcache = c;
  }
  if (!c->file) return NULL;
  if (!strcmp(key, "path")) return strdup(c->file);
  char *s = read_file(c->file, NULL), *v = s ? ini_get(s, "Desktop Entry", key) : NULL;
  free(s);
  return v;
}

pixman_image_t *icon_from_memory(const uint8_t *buf, size_t len, int px) {
  int w, h, ch;
  if (!buf || !len) return NULL;
  pixman_image_t *j = jpeg_icon(NULL, buf, len, px);
  if (j) return j;
  uint8_t *rgba = stbi_load_from_memory(buf, (int)len, &w, &h, &ch, 4);
  if (!rgba) return NULL;
  pixman_image_t *img = from_rgba(rgba, w, h, px);
  stbi_image_free(rgba);
  return img;
}

