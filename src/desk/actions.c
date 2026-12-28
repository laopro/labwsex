/* desk/actions.c: lo que el menu de un icono ofrece segun el tipo de archivo (ACTIONS), y las acciones propias de Thunar (uca.xml) */
#include "desk/desk.h"
#include <fnmatch.h>
#include <limits.h>

/* Una accion nueva es una linea: sale si TODO lo elegido es de esa clase. "sh" recibe los archivos en "$@" y ~/.config/labwc en "$0".
 * many: el texto con varios archivos (NULL: solo sirve con uno). wait: si algo escribe, es un error y se avisa */
static const struct { unsigned kind; bool low, wait; const char *one, *many, *sh; } ACTIONS[] = {
  {K_ARCHIVE, 0, 1, "Extract here", "Extract here", "exec \"$0/archive\" here \"$@\""},
  {K_ARCHIVE, 0, 1, "Extract to “%s”", "Extract to separate folders", "exec \"$0/archive\" folder \"$@\""},
  {K_IMAGE, 0, 1, "Set as desktop background", NULL, "exec \"$0/bin/labwc-settings\" wallpaper \"$1\" 2>&1"},
  {K_DIR, 0, 0, "Open in terminal", NULL, "cd \"$1\" && exec \"$0/terminal\""},
  {K_PROG, 0, 0, "Run in terminal", NULL, "cd \"${1%/*}\" && chmod u+x \"$1\" && exec \"$0/terminal\" -e sh -c "
                                          "'\"$1\"; printf \"\\n[Press Enter to close]\"; read x' sh \"$1\""},
  {K_ANY, 1, 1, "Compress to ZIP file", "Compress to ZIP file", "exec \"$0/archive\" zip \"$@\""},
  {K_ANY, 1, 0, "Copy path", "Copy paths", "wl-copy -- \"$(printf '%s\\n' \"$@\")\""},
};
static char *with_stem(const char *label, const char *path) { /* "%s": el nombre sin extension, como lo hace config/labwc/archive */
  const char *name = strrchr(path, '/') + 1, *tar = strstr(name, ".tar."), *end = tar && tar > name ? tar : strrchr(name, '.');
  int n = end && end > name ? (int)(end - name) : (int)strlen(name), k = strcspn(label, "%");
  bool cut = n > 32;
  if (cut) for (n = 32; (name[n] & 0xC0) == 0x80; n--) {} /* sin partir una letra */
  char *out;
  return asprintf(&out, "%.*s%.*s%s%s", k, label, n, name, cut ? "…" : "", label + k + 2) < 0 ? NULL : out;
}
void actions_add(Sel *s, bool low) {
  for (size_t i = 0; i < sizeof ACTIONS / sizeof *ACTIONS; i++) {
    const char *label = s->n == 1 ? ACTIONS[i].one : ACTIONS[i].many;
    if (ACTIONS[i].low != low || !(s->kinds & ACTIONS[i].kind) || !label) continue;
    char *own = strchr(label, '%') ? with_stem(label, s->path[0]) : NULL;
    sel_cmd(s, own ? own : label, ACTIONS[i].sh, .wait = ACTIONS[i].wait, .what = ACTIONS[i].kind == K_ARCHIVE ? "Could not extract" : label);
    free(own);
  }
}

/* ---------- acciones propias de Thunar (Edit > Configure custom actions) ---------- */
static char *tag(const char *a, const char *end, const char *name) { /* <name>texto</name>, o NULL si no esta */
  char pat[32];
  snprintf(pat, sizeof pat, "<%s>", name);
  const char *p = strstr(a, pat);
  if (!p || p > end) return NULL;
  p += strlen(pat);
  const char *q = strchr(p, '<');
  if (!q || q > end) return NULL;
  char *out = malloc(q - p + 1), *o = out;
  while (p < q) { char k = xml_entity(&p); *o++ = k ? k : *p++; }
  *o = 0;
  return out;
}
static bool fits(const Sel *s, const char *a, const char *end) {
  char *pat = tag(a, end, "patterns"), *range = tag(a, end, "range");
  int lo = 1, hi = INT_MAX, k = range ? sscanf(range, "%d-%d", &lo, &hi) : 0;
  if (k == 1) hi = lo;
  bool ok = k < 1 || (s->n >= lo && s->n <= hi);
  for (int i = 0; ok && i < s->n; i++) { /* cada archivo: algun patron y su tipo */
    bool hit = !pat || !*pat;
    char *copy = strdup(pat ? pat : ""), *sv;
    for (char *g = strtok_r(copy, ";", &sv); g && !hit; g = strtok_r(NULL, ";", &sv)) hit = !fnmatch(g, strrchr(s->path[i], '/') + 1, FNM_CASEFOLD);
    free(copy);
    ok = hit;
  }
  static const struct { const char *tag, *mime; } TYPES[] = {{"<directories", "inode/directory"}, {"<audio-files", "audio/"}, {"<image-files", "image/"},
                                                             {"<text-files", "text/"}, {"<video-files", "video/"}};
  for (int i = 0; ok && i < s->nmime; i++) {
    bool hit = false, known = false;
    for (size_t j = 0; j < sizeof TYPES / sizeof *TYPES; j++) {
      if (strncmp(s->mime[i], TYPES[j].mime, strlen(TYPES[j].mime))) continue;
      const char *p = strstr(a, TYPES[j].tag);
      known = true;
      hit |= p && p < end;
    }
    const char *p = strstr(a, "<other-files");
    ok = known ? hit : p && p < end;
  }
  free(pat); free(range);
  return ok;
}
static void quoted(FILE *f, const char *s) { /* 'texto' para sh */
  fputc('\'', f);
  for (; *s; s++) if (*s == '\'') fputs("'\\''", f); else fputc(*s, f);
  fputc('\'', f);
}
/* %f archivo, %d su carpeta, %n su nombre, %u su direccion; en mayuscula, los de todos */
static char *expand(const Sel *s, const char *cmd) {
  char *out = NULL;
  size_t len;
  FILE *f = open_memstream(&out, &len);
  for (const char *p = cmd; f && *p; p++) {
    if (*p != '%' || !p[1]) { fputc(*p, f); continue; }
    char c = *++p, l = c | 32;
    if (c == '%') { fputc('%', f); continue; }
    if (!strchr("fdnu", l)) continue;
    for (int i = 0; i < (c == l ? 1 : s->n); i++) {
      const char *path = s->path[i], *name = strrchr(path, '/') + 1;
      char *own = l == 'd' ? strndup(path, name - 1 - path) : l == 'u' ? file_uris(&s->path[i], 1) : strdup(l == 'n' ? name : path);
      own[strcspn(own, "\r\n")] = 0;
      if (i) fputc(' ', f);
      quoted(f, own);
      free(own);
    }
  }
  if (f) fclose(f);
  return out;
}
void thunar_actions_add(Sel *s) {
  char *cfg = xdg_dir("XDG_CONFIG_HOME", ".config"), *xml = read_in(cfg, "Thunar/uca.xml");
  free(cfg);
  int n = 0;
  for (const char *a = xml, *end; n < 12 && a && (a = strstr(a, "<action>")) && (end = strstr(a, "</action>")); a = end) {
    char *name = tag(a, end, "name"), *cmd = tag(a, end, "command");
    /* la de fabrica de Thunar, "Open Terminal Here", ya esta en ACTIONS */
    if (name && *name && cmd && *cmd && !strstr(cmd, "--launch TerminalEmulator") && fits(s, a, end)) {
      char *line = expand(s, cmd);
      if (line) { sel_cmd(s, name, line, .icon = tag(a, end, "icon")); n++; }
      free(line);
    }
    free(name); free(cmd);
  }
  free(xml);
}
