/* notify/history.c: historial de avisos (guardado en ~/.cache) y No molestar */
#include "notify/notify.h"

static Hist *history;

static NoteView view(const Hist *h) { return (NoteView){h->id, h->app, h->summary, h->body, h->icon, h->entry, h->when}; }
int notify_history(NoteView *out, int max) {
  int n = 0;
  for (Hist *h = history; h && n < max; h = h->next) out[n++] = view(h);
  return n;
}
bool notify_find(uint32_t id, NoteView *out) {
  for (Hist *h = history; h; h = h->next) if (h->id == id) { *out = view(h); return true; }
  return false;
}
void note_free(Note *n) {
  if (n->timer) sd_event_source_disable_unref(n->timer);
  free(n->app); free(n->summary); free(n->body); free(n->icon); free(n->entry); free(n->sync);
  for (int i = 0; i < n->nactions * 2; i++) free(n->actions[i]);
  free(n->actions);
  if (n->img) pixman_image_unref(n->img);
  free(n->raw);
  free(n);
}

static void hist_free(Hist *h) {
  free(h->app); free(h->summary); free(h->body); free(h->icon); free(h->entry);
  free(h);
}

/* ---------- historial para el panel ---------- */
static void json_str(FILE *f, const char *s) {
  fputc('"', f);
  for (; s && *s; s++) {
    unsigned char c = *s;
    if (c == '"' || c == '\\') fprintf(f, "\\%c", c);
    else if (c == '\n') fputs("\\n", f);
    else if (c < 0x20) fprintf(f, "\\u%04x", c);
    else fputc(c, f);
  }
  fputc('"', f);
}
static void history_write(void) {
  char *p = path_join(G.rt, "labwc-notif.json");
  FILE *f = save_begin(p);
  if (f) {
    fputc('[', f);
    for (Hist *h = history; h; h = h->next) {
      fprintf(f, "%s{\"id\":%u,\"time\":%lld,\"app_name\":", h == history ? "" : ",", h->id, (long long)h->when);
      json_str(f, h->app);
      fputs(",\"summary\":", f); json_str(f, h->summary);
      fputs(",\"body\":", f); json_str(f, h->body);
      fputs(",\"app_icon\":", f); json_str(f, h->icon);
      fputs(",\"desktop_entry\":", f); json_str(f, h->entry);
      fputc('}', f);
    }
    fputs("]\n", f);
  }
  save_end(f, p, true);
  free(p);
}
/* icono de avisos de la barra: lleno si hay avisos sin ver (como el Centro de actividades de Windows 10) */
static int unread;
int notify_unread(void) { return unread; }
bool notify_has_history(void) { return history != NULL; }
void notify_seen(void) { if (unread) { unread = 0; bar_dirty_all(); } }
bool app_muted(const char *app) {
  if (!*app || !*S.muted) return false;
  char buf[sizeof S.muted], *p = buf, *name;
  strcpy(buf, S.muted);
  while ((name = strsep(&p, ","))) {
    name += strspn(name, " ");
    size_t n = strlen(name);
    while (n && name[n - 1] == ' ')
      name[--n] = 0;
    if (!strcasecmp(name, app)) return true;
  }
  return false;
}
void history_trim(int limit) {
  Hist **p = &history;
  for (int i = 0; *p && i < limit; i++) p = &(*p)->next;
  while (*p) {
    Hist *h = *p;
    *p = h->next;
    hist_free(h);
  }
  unread = MIN(unread, limit);
  history_write();
}
void history_add(Note *n) {
  if (!S.notif_history) return;
  unread++;
  bar_dirty_all();
  Hist *h = calloc(1, sizeof *h);
  h->id = n->id;
  h->when = time(NULL);
  h->app = strdup(n->app); h->summary = strdup(n->summary); h->body = strdup(n->body);
  h->icon = strdup(n->icon); h->entry = strdup(n->entry ? n->entry : "");
  /* si reemplaza a otro con el mismo id, quitar el viejo */
  int k = 0;
  for (Hist **p = &history; *p; p = &(*p)->next, k++)
    if ((*p)->id == h->id) { if (k < unread - 1) unread--; /* ya contaba */ Hist *o = *p; *p = o->next; hist_free(o); break; }
  h->next = history;
  history = h;
  history_trim(S.notif_history);
  pane_notes_changed();
}
void notify_remove(const uint32_t *ids, int n) {
  for (Hist **p = &history; *p;) {
    int i = 0;
    while (i < n && ids[i] != (*p)->id) i++;
    if (i == n) { p = &(*p)->next; continue; }
    Hist *h = *p;
    *p = h->next;
    hist_free(h);
  }
  history_write();
  bar_dirty_all();
}
void notify_clear(void) {
  history_trim(0);
  bar_dirty_all();
}
/* ---------- recuperar el historial si el programa se reinicio ---------- */
static char *jstr(const char **pp) {
  const char *p = *pp + 1;
  size_t cap = 64, n = 0;
  char *r = malloc(cap);
  while (*p && *p != '"') {
    char c = *p++;
    if (c == '\\' && *p) {
      c = *p++;
      if (c == 'n') c = '\n';
      else if (c == 'u') { unsigned v = 0; sscanf(p, "%4x", &v); p += strnlen(p, 4); c = v < 128 ? (char)v : ' '; }
    }
    if (n + 2 > cap) r = realloc(r, cap *= 2);
    r[n++] = c;
  }
  r[n] = 0;
  *pp = *p ? p + 1 : p;
  return r;
}
void history_load(void) {
  char *txt = read_in(G.rt, "labwc-notif.json");
  if (!txt) return;
  Hist **tail = &history;
  const char *p = txt;
  while ((p = strchr(p, '{'))) {
    Hist *h = calloc(1, sizeof *h);
    p++;
    while (*p && *p != '}') {
      while (*p && *p != '"' && *p != '}') p++;
      if (*p != '"') break;
      char *key = jstr(&p);
      while (*p == ':' || *p == ' ') p++;
      if (*p == '"') {
        char *v = jstr(&p);
        char **dst = !strcmp(key, "app_name") ? &h->app : !strcmp(key, "summary") ? &h->summary : !strcmp(key, "body") ? &h->body
                     : !strcmp(key, "app_icon") ? &h->icon : !strcmp(key, "desktop_entry") ? &h->entry : NULL;
        if (dst) { free(*dst); *dst = v; } else free(v);
      } else {
        if (!strcmp(key, "id")) h->id = strtoul(p, NULL, 10);
        else if (!strcmp(key, "time")) h->when = strtoll(p, NULL, 10);
        while (*p && *p != ',' && *p != '}') p++;
      }
      free(key);
      if (*p == ',') p++;
    }
    if (!h->id) { hist_free(h); continue; }
    char **f[] = {&h->app, &h->summary, &h->body, &h->icon, &h->entry};
    for (int i = 0; i < 5; i++) if (!*f[i]) *f[i] = strdup("");
    if (h->id >= next_id) next_id = h->id + 1; /* los numeros siguen */
    *tail = h;
    tail = &h->next;
  }
  free(txt);
}
