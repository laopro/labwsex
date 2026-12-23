/* notify/history.c: historial de avisos (guardado en ~/.cache) y No molestar */
#include "notify/notify.h"

static Hist *history;

int notify_history(NoteView *out, int max) {
  int n = 0;
  for (Hist *h = history; h && n < max; h = h->next)
    out[n++] = (NoteView){h->id, h->app, h->summary, h->body, h->icon, h->entry};
  return n;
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
  char *p = path_join(G.rt, "labwc-notif.json"), *tmp;
  if (asprintf(&tmp, "%s.tmp", p) < 0) { free(p); return; }
  FILE *f = fopen(tmp, "we");
  if (f) {
    fputc('[', f);
    for (Hist *h = history; h; h = h->next) {
      fprintf(f, "%s{\"id\":%u,\"app_name\":", h == history ? "" : ",", h->id);
      json_str(f, h->app);
      fputs(",\"summary\":", f); json_str(f, h->summary);
      fputs(",\"body\":", f); json_str(f, h->body);
      fputs(",\"app_icon\":", f); json_str(f, h->icon);
      fputs(",\"desktop_entry\":", f); json_str(f, h->entry);
      fputc('}', f);
    }
    fputs("]\n", f);
    fclose(f);
    rename(tmp, p);
  }
  free(tmp); free(p);
}
/* icono de avisos de la barra: lleno si hay avisos sin ver (como el Centro de actividades de Windows 10) */
static int unread;
int notify_unread(void) { return unread; }
int notify_count(void) { int k = 0; for (Hist *h = history; h; h = h->next) k++; return k; }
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
void history_trim(void) {
  int k = 0;
  for (Hist **p = &history; *p;) {
    if (++k > S.notif_history) {
      Hist *o = *p;
      *p = o->next;
      free(o->app);
      free(o->summary);
      free(o->body);
      free(o->icon);
      free(o->entry);
      free(o);
    } else
      p = &(*p)->next;
  }
  unread = MIN(unread, S.notif_history);
  history_write();
}
void history_add(Note *n) {
  if (!S.notif_history) return;
  unread++;
  bar_dirty_all();
  Hist *h = calloc(1, sizeof *h);
  h->id = n->id;
  h->app = strdup(n->app); h->summary = strdup(n->summary); h->body = strdup(n->body);
  h->icon = strdup(n->icon); h->entry = strdup(n->entry ? n->entry : "");
  /* si reemplaza a otro con el mismo id, quitar el viejo */
  for (Hist **p = &history; *p; p = &(*p)->next)
    if ((*p)->id == h->id) { Hist *o = *p; *p = o->next; free(o->app); free(o->summary); free(o->body); free(o->icon); free(o->entry); free(o); break; }
  h->next = history;
  history = h;
  history_trim();
}
bool dnd_active(void) {
  char *p = path_join(G.rt, "labwc-dnd");
  bool r = !access(p, F_OK);
  free(p);
  return r;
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
      else if (c == 'u') { unsigned v = 0; sscanf(p, "%4x", &v); p += strlen(p) >= 4 ? 4 : strlen(p); c = v < 128 ? (char)v : ' '; }
    }
    if (n + 2 > cap) r = realloc(r, cap *= 2);
    r[n++] = c;
  }
  r[n] = 0;
  *pp = *p ? p + 1 : p;
  return r;
}
void history_load(void) {
  char *path = path_join(G.rt, "labwc-notif.json"), *txt = read_file(path, NULL);
  free(path);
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
        while (*p && *p != ',' && *p != '}') p++;
      }
      free(key);
      if (*p == ',') p++;
    }
    if (!h->id) { free(h->app); free(h->summary); free(h->body); free(h->icon); free(h->entry); free(h); continue; }
    char **f[] = {&h->app, &h->summary, &h->body, &h->icon, &h->entry};
    for (int i = 0; i < 5; i++) if (!*f[i]) *f[i] = strdup("");
    if (h->id >= next_id) next_id = h->id + 1; /* los numeros siguen: "Clear all" los usa */
    *tail = h;
    tail = &h->next;
  }
  free(txt);
}
