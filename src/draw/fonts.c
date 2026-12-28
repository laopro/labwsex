/* draw/fonts.c: elegir y cachear fuentes sin mantener fontconfig en memoria */
#include "draw/draw.h"
#include <fontconfig/fontconfig.h>

struct fcft_font *font_cache[F_NKIND][4];
/* Fontconfig guarda ~1.5 MB (sus reglas y un patron por cada fuente de respaldo del sistema) aunque se use una sola.
 * Aqui se consulta completo solo un momento y se queda una configuracion minima con las fuentes que hacen falta: Selawik
 * y, cuando un texto trae letras que no tiene (emoji, chino, arabe...), la que elegiria el sistema para ellas. */
#define NFACE 24
static FcConfig *mini;
static FcPattern *face[NFACE]; /* en el orden en que las prefiere el sistema */
static int face_rank[NFACE], nface;
char *font_name;        /* familias + suavizado: lo que se le pide a fcft */
static FcCharSet *known;       /* letras fuera de la principal ya resueltas: las que gana cada fuente cargada, y las que nadie tiene */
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
    if (j != i && (is_color(all->fonts[j]) ? j < i || !col : j < i && !col) &&
        FcPatternGetCharSet(all->fonts[j], FC_CHARSET, 0, &cs) == FcResultMatch && FcCharSetIntersectCount(w, cs)) {
      t = FcCharSetSubtract(w, cs);
      FcCharSetDestroy(w);
      w = t;
    }
  if (!w) return;
  FcCharSetMerge(known, w, NULL);
  FcCharSetDestroy(w);
}
/* copia con sus letras aparte: las de FcPatternDuplicate siguen en la cache de fontconfig y la dejan cargada (~1 MB por carpeta) */
static FcPattern *face_copy(FcPattern *p) {
  FcPattern *f = FcPatternDuplicate(p);
  FcCharSet *cs, *own = FcCharSetCreate();
  if (f && own && FcPatternGetCharSet(f, FC_CHARSET, 0, &cs) == FcResultMatch && FcCharSetMerge(own, cs, NULL)) {
    FcPatternDel(f, FC_CHARSET);
    FcPatternAddCharSet(f, FC_CHARSET, own);
  }
  if (own) FcCharSetDestroy(own);
  return f;
}
static bool face_add(FcPattern *p, int rank) {
  for (int i = 0; i < nface; i++) if (face_rank[i] == rank) return true;
  FcPattern *f = nface < NFACE ? face_copy(p) : NULL;
  if (!f) return false;
  int i = nface++;
  for (; i > 0 && face_rank[i - 1] > rank; i--) { face[i] = face[i - 1]; face_rank[i] = face_rank[i - 1]; }
  face[i] = f;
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
static void fonts_key(char *out, size_t n) {
  static const char *const sys[] = {"/etc/fonts", "/etc/fonts/conf.d", "/etc/fonts/fonts.conf", "/etc/fonts/local.conf", "/var/cache/fontconfig",
      "/usr/share/fonts", "/usr/local/share/fonts"};
  static const char *const own[] = {".config/fontconfig", ".config/fontconfig/fonts.conf", ".config/fontconfig/conf.d", ".fonts", ".fonts.conf",
      ".local/share/fonts", ".cache/fontconfig"};
  size_t k = snprintf(out, n, "3 %d", FcGetVersion());
  for (int i = 0; i < 14; i++) {
    struct stat st;
    char *p = i < 7 ? strdup(sys[i]) : path_join(G.home, own[i - 7]);
    bool ok = stat(p, &st) == 0;
    k += snprintf(out + k, n - k, " %lld.%ld", ok ? (long long)st.st_mtim.tv_sec : 0, ok ? st.st_mtim.tv_nsec : 0);
    free(p);
  }
}
static void fonts_save(void) { /* clave, nombre, y una linea "orden indice mtime archivo" por fuente */
  char key[700], *p = cache_file("fonts");
  fonts_key(key, sizeof key);
  FILE *f = getenv("FONTCONFIG_FILE") || getenv("FONTCONFIG_PATH") ? NULL : save_begin(p);
  if (f) {
    fprintf(f, "%s\n%s\n", key, font_name);
    bool ok = nface > 0;
    for (int i = 0; i < nface && face_rank[i] <= 2; i++) {
      FcChar8 *file;
      int idx = 0;
      struct stat st;
      ok &= FcPatternGetString(face[i], FC_FILE, 0, &file) == FcResultMatch && stat((char *)file, &st) == 0;
      if (!ok) break;
      FcPatternGetInteger(face[i], FC_INDEX, 0, &idx);
      fprintf(f, "%d %d %lld %s\n", face_rank[i], idx, (long long)st.st_mtim.tv_sec, (char *)file);
    }
    save_end(f, p, ok);
  }
  free(p);
}
static bool fonts_restore(void) {
  char key[700], *p = cache_file("fonts"), *t = getenv("FONTCONFIG_FILE") || getenv("FONTCONFIG_PATH") ? NULL : read_file(p, NULL), *save = NULL;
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
static void face_weight(FcConfig *full, FcPattern *normal, const char *query, int rank) { /* la misma letra con otro grosor, si la hay */
  FcResult r;
  FcPattern *q = font_query(full, query), *m = FcFontMatch(full, q, &r);
  FcChar8 *a, *b;
  if (m && FcPatternGetString(m, FC_FILE, 0, &a) == FcResultMatch && FcPatternGetString(normal, FC_FILE, 0, &b) == FcResultMatch &&
      strcmp((char *)a, (char *)b)) {
    FcFontSet *sys = FcConfigGetFonts(full, FcSetSystem);
    for (int i = 0; sys && i < sys->nfont; i++) /* el patron original: el de FcFontMatch ya viene mezclado con la busqueda */
      if (FcPatternGetString(sys->fonts[i], FC_FILE, 0, &b) == FcResultMatch && !strcmp((char *)a, (char *)b)) { face_add(sys->fonts[i], rank); break; }
  }
  if (m) FcPatternDestroy(m);
  FcPatternDestroy(q);
}
static void fonts_load(const char *s) { /* busca en el sistema las letras de s que falten */
  FcConfig *full = FcInitLoadConfigAndFonts();
  if (!full) { mini_off = !mini; return; }
  FcResult r;
  FcPattern *q = font_query(full, FONT);
  FcFontSet *all = FcFontSort(full, q, FcTrue, NULL, &r);
  if (!known) known = FcCharSetCreate();
  bool ok = known && all && all->nfont > 0;
  bool first = !nface;
  if (ok && first) {
    face_add(all->fonts[0], 0);
    face_weight(full, all->fonts[0], FONT ":weight=light", 1); /* reloj del bloqueo */
    face_weight(full, all->fonts[0], FONT ":weight=semibold", 2);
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
  for (int k = 0; k < F_MID; k++) for (int i = 0; i < 4; i++) if (font_cache[k][i]) { fcft_destroy(font_cache[k][i]); font_cache[k][i] = NULL; }
  text_px_reset();
  malloc_trim(0);
}
void fonts_need(const char *s) { /* antes de medir o dibujar s */
  if (mini_off) return;
  if (!mini && !fonts_restore()) { fonts_load("…"); if (mini_off) return; }
  for (const char *p = s; p && *p;) {
    if (!(*p & 0x80)) { p++; continue; }
    if (cp_missing(utf8_next(&p))) { fonts_load(s); return; }
  }
}
