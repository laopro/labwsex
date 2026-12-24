/* bar/volume.c: volumen: icono, teclas y el indicador en pantalla */
#include "bar/bar.h"

struct VolState vol = {.pct = -2};
void bar_set_volume(int pct, bool muted) {
  if (pct == vol.pct && muted == vol.muted) return;
  const char *q = muted || pct == 0 ? "muted" : pct < 0 || pct >= 66 ? "high" : pct >= 33 ? "medium" : "low";
  vol.pct = pct; vol.muted = muted;
  snprintf(vol.icon[0], sizeof vol.icon[0], "audio-volume-%s-panel", q); /* Papirus: la version de panel */
  snprintf(vol.icon[1], sizeof vol.icon[1], "audio-volume-%s-symbolic", q);
  bar_dirty_all();
}
static void vol_got(const char *out, int st, void *u) {
  /* wpctl: "Volume: 0.45 [MUTED]"; pactl: "...  45% ..." y "Mute: yes" */
  const char *v = strstr(out, "Volume: ");
  if (v && !u) { bar_set_volume((int)(atof(v + 8) * 100 + .5), strstr(out, "MUTED") != NULL); return; }
  if (!u) { /* sin wpctl: pulseaudio */
    const char *a[] = {"sh", "-c", "pactl get-sink-volume @DEFAULT_SINK@; pactl get-sink-mute @DEFAULT_SINK@", NULL};
    capture(a, vol_got, (void *)1);
    return;
  }
  const char *p = strchr(out, '%');
  if (!p) { bar_set_volume(-1, 0); return; }
  while (p > out && p[-1] >= '0' && p[-1] <= '9') p--;
  bar_set_volume(atoi(p), strstr(out, "Mute: yes") != NULL);
}
void bar_refresh_volume(void) {
  /* sin servidor de sonido en marcha (se mira su socket) no se arranca uno solo para leer el volumen */
  char *pw = path_join(G.rt, "pipewire-0"), *pa = path_join(G.rt, "pulse/native");
  bool server = !access(pw, F_OK) || !access(pa, F_OK);
  free(pw); free(pa);
  if (!server) { bar_set_volume(-1, 0); return; }
  const char *a[] = {"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL};
  capture(a, vol_got, NULL);
}
/* wpctl ORDEN sobre la salida (o el microfono) y luego fn; op: "5%+", "5%-", "toggle"... */
static void wpctl(bool mic, const char *op, CaptureFn fn) {
  const char *dev = mic ? "@DEFAULT_AUDIO_SOURCE@" : "@DEFAULT_AUDIO_SINK@";
  const char *vol[] = {"wpctl", "set-volume", "-l", "1", dev, op, NULL}, *mute[] = {"wpctl", "set-mute", dev, op, NULL};
  capture(strchr(op, '%') ? vol : mute, fn, (void *)(intptr_t)mic);
}
static void vol_changed(const char *out, int st, void *u) { bar_refresh_volume(); }
void volume_step(int dir) { wpctl(false, dir > 0 ? "5%+" : "5%-", vol_changed); }
void volume_mute(void) { wpctl(false, "toggle", vol_changed); }
/* teclas de volumen, microfono y brillo ("osd vol up"...): wpctl para cambiar y leer, y el indicador lo dibuja la barra */
static void osd_got(const char *out, int st, void *mic) {
  const char *v = strstr(out, "Volume: ");
  if (!v) return;
  int pct = (int)(atof(v + 8) * 100 + .5);
  bool muted = strstr(out, "MUTED") != NULL;
  if (mic) { notify_osd(muted ? "microphone-sensitivity-muted" : "audio-input-microphone", muted ? "Microphone off" : "Microphone on", -1); return; }
  bar_set_volume(pct, muted);
  char t[32];
  snprintf(t, sizeof t, "Volume %d%%", pct);
  notify_osd(muted ? "audio-volume-muted" : "audio-volume-high", muted ? "Muted" : t, pct);
}
static void osd_set(const char *out, int st, void *mic) {
  const char *a[] = {"wpctl", "get-volume", mic ? "@DEFAULT_AUDIO_SOURCE@" : "@DEFAULT_AUDIO_SINK@", NULL};
  capture(a, osd_got, mic);
}
void bar_osd(const char *w) {
  if (!strcmp(w, "bright up") || !strcmp(w, "bright down")) {
    int p = brightness_step(!strcmp(w, "bright up") ? 1 : -1);
    if (p >= 0) { char t[32]; snprintf(t, sizeof t, "Brightness %d%%", p); notify_osd("display-brightness", t, p); }
    return;
  }
  if (!strcmp(w, "mic")) { wpctl(true, "toggle", osd_set); return; }
  if (!strcmp(w, "vol mute")) { wpctl(false, "toggle", osd_set); return; }
  bool up = !strcmp(w, "vol up");
  if (!up && strcmp(w, "vol down")) return;
  if (up && vol.muted) { const char *a[] = {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "0", NULL}; spawn(a, -1); }
  wpctl(false, up ? "5%+" : "5%-", osd_set);
}
