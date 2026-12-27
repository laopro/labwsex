/* system/clipboard.c: vigilar el portapapeles, guardarlo con cliphist y conservarlo al cerrar la app */
#include "system/system.h"

struct ext_data_control_device_v1 *clip_dev;
static char *cliphist;
static char clip_last_id[24], clip_last_type[64]; /* "text" o "image/png", "image/jpeg"... */
static struct ext_data_control_source_v1 *clip_own;
sd_event_source *clip_restore_timer;
static unsigned clip_store_seq;
static const char *const CLIP_TEXT[] = {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING", "TEXT", NULL};
static void src_send(void *d, struct ext_data_control_source_v1 *src, const char *mime, int fd) {
  bool want_img = !strncmp(mime, "image/", 6), is_img = !strncmp(clip_last_type, "image/", 6);
  if (*clip_last_id && want_img == is_img) {
    const char *v[] = {cliphist, "decode", clip_last_id, NULL};
    spawn_out(v, fd);
  }
  close(fd);
}
static void src_cancelled(void *d, struct ext_data_control_source_v1 *src) {
  ext_data_control_source_v1_destroy(src);
  if (clip_own == src) clip_own = NULL;
}
static const struct ext_data_control_source_v1_listener SRC_EV = {src_send, src_cancelled};
static void clip_restore(void) {
  if (!*clip_last_id || clip_own || !G.dctl || !clip_dev) return;
  clip_own = ext_data_control_manager_v1_create_data_source(G.dctl);
  ext_data_control_source_v1_add_listener(clip_own, &SRC_EV, NULL);
  if (!strncmp(clip_last_type, "image/", 6)) ext_data_control_source_v1_offer(clip_own, clip_last_type);
  else for (int i = 0; CLIP_TEXT[i]; i++) ext_data_control_source_v1_offer(clip_own, CLIP_TEXT[i]);
  ext_data_control_source_v1_offer(clip_own, MARK);
  ext_data_control_device_v1_set_selection(clip_dev, clip_own);
}
Offer *clip_offer;
static int clip_restore_later(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(clip_restore_timer);
  clip_restore_timer = NULL;
  if (!clip_offer) clip_restore(); /* sigue vacio: la app que copio se cerro */
  return 0;
}
static void restore_soon(void) { /* vacio: esperar; si una app pone algo enseguida, no se toca nada */
  if (!clip_offer && !clip_restore_timer && *clip_last_id && !clip_own) clip_restore_timer = timer_after(1500, clip_restore_later, NULL);
}
/* despues de guardar: recordar que entrada es y de que tipo, desde cliphist mismo */
static void got_head(const char *out, int st, void *u) {
  if ((uintptr_t)u != clip_store_seq) return; /* ya hubo otra copia despues */
  const char *tab = strchr(out, '\t');
  if (!tab || tab - out >= (long)sizeof clip_last_id) return;
  memcpy(clip_last_id, out, tab - out);
  clip_last_id[tab - out] = 0;
  const char *bin = strstr(tab, "[[ binary data ");
  if (bin) { /* "[[ binary data 6 KiB png 800x40 ]]" */
    char fmt[16] = "png";
    sscanf(bin, "[[ binary data %*s %*s %15s", fmt);
    snprintf(clip_last_type, sizeof clip_last_type, "image/%s", !strcmp(fmt, "jpg") ? "jpeg" : fmt);
  } else snprintf(clip_last_type, sizeof clip_last_type, "text");
  restore_soon(); /* la app se pudo cerrar mientras se guardaba */
}
static void clip_stored(int status, void *u) {
  if (status || (uintptr_t)u != clip_store_seq) return; /* no se guardo, o ya hubo otra copia */
  const char *v[] = {"/bin/sh", "-c", "cliphist list | head -n 1", NULL};
  capture(v, got_head, u);
}

static void offer_free(Offer *f) {
  if (!f) return;
  for (int i = 0; i < f->n; i++) free(f->mime[i]);
  ext_data_control_offer_v1_destroy(f->o);
  free(f);
}
static void o_offer(void *d, struct ext_data_control_offer_v1 *o, const char *mime) {
  Offer *f = d;
  if (f->n < 48) f->mime[f->n++] = strdup(mime);
}
static const struct ext_data_control_offer_v1_listener OFFER_EV = {o_offer};
static void d_offer(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  Offer *f = calloc(1, sizeof *f);
  f->o = o;
  ext_data_control_offer_v1_add_listener(o, &OFFER_EV, f);
}
bool offer_has(Offer *f, const char *m) {
  for (int i = 0; i < f->n; i++) if (!strcmp(f->mime[i], m)) return true;
  return false;
}
static const char *offer_pick(Offer *f) {
  if (offer_has(f, "x-kde-passwordManagerHint")) return NULL; /* contrasenas: no se guardan */
  for (int t = 0; CLIP_TEXT[t]; t++) if (offer_has(f, CLIP_TEXT[t])) return CLIP_TEXT[t];
  for (int i = 0; i < f->n; i++) if (!strcmp(f->mime[i], "image/png")) return f->mime[i];
  for (int i = 0; i < f->n; i++) if (!strncmp(f->mime[i], "image/", 6)) return f->mime[i];
  return NULL;
}
static void d_selection(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  Offer *f = o ? ext_data_control_offer_v1_get_user_data(o) : NULL;
  offer_free(clip_offer);
  clip_offer = f;
  if (!f) { restore_soon(); return; }
  if (clip_restore_timer) { sd_event_source_disable_unref(clip_restore_timer); clip_restore_timer = NULL; }
  if (offer_has(f, MARK) || !cliphist) return; /* nuestra propia copia: ya esta en el historial */
  const char *mime = offer_pick(f);
  if (!mime) { *clip_last_id = 0; clip_store_seq++; return; } /* contrasena u otra cosa: no ofrecer nada viejo en su lugar, ni lo que aun se guarda */
  int p[2];
  if (pipe2(p, O_CLOEXEC)) return;
  ext_data_control_offer_v1_receive(o, mime, p[1]);
  wl_display_flush(G.dpy);
  close(p[1]);
  char max[16];
  snprintf(max, sizeof max, "%d", S.clip_max);
  const char *v[] = {cliphist, "-max-items", max, "-max-dedupe-search", "25", "store", NULL};
  *clip_last_id = 0;
  wait_child(spawn(v, p[0]), clip_stored, (void *)(uintptr_t)++clip_store_seq); /* cliphist lee directo de la app */
  close(p[0]);
}
static void d_finished(void *d, struct ext_data_control_device_v1 *dv) {
  ext_data_control_device_v1_destroy(dv);
  clip_dev = NULL;
}
static void d_primary(void *d, struct ext_data_control_device_v1 *dv, struct ext_data_control_offer_v1 *o) {
  if (o) offer_free(ext_data_control_offer_v1_get_user_data(o));
}
static const struct ext_data_control_device_v1_listener DEV_EV = {d_offer, d_selection, d_finished, d_primary};
char *cliphist_found(const char *name) {
  const char *path = getenv("PATH");
  char *dirs = strdup(path ? path : "/usr/bin"), *save, *t, *r = NULL;
  for (t = strtok_r(dirs, ":", &save); t && !r; t = strtok_r(NULL, ":", &save)) {
    char *f = path_join(t, name);
    if (!access(f, X_OK)) r = f; else free(f);
  }
  free(dirs);
  return r;
}
void clip_init(void) {
  if (!G.dctl || !G.seat) return;
  cliphist = cliphist_found("cliphist"); /* sin cliphist no hay historial, pero copiar archivos del escritorio sigue sirviendo */
  clip_dev = ext_data_control_manager_v1_get_data_device(G.dctl, G.seat);
  ext_data_control_device_v1_add_listener(clip_dev, &DEV_EV, NULL);
}
