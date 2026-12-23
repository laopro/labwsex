/* pane/sound.c: panel de sonido: volumen, salida y microfono (pactl) */
#include "pane/pane.h"

static void vol_send(int id);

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
Out *sound_outs; /* 24, se piden al leer las tarjetas y se sueltan al cerrar */
int sound_nouts;
/* audifonos Bluetooth: a veces quedan con el perfil apagado (sin salida) y no salian en la lista */
typedef struct { char addr[24], desc[64]; } BtOut;
static BtOut sound_bts[8];
static int sound_nbts;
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
  sound_nouts = sound_nbts = 0;
  if (!sound_outs && !(sound_outs = calloc(24, sizeof *sound_outs))) { free(out); return; }
  for (char *l = out ? strtok_r(out, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
    int tabs = strspn(l, "\t");
    l += tabs;
    if (!strncmp(l, "Card #", 6)) { card[0] = active[0] = 0; npr = sec = 0; o = NULL; continue; }
    if (tabs == 1) {
      if (!strncmp(l, "Name: ", 6)) snprintf(card, sizeof card, "%s", l + 6);
      sec = !strncmp(l, "Profiles:", 9) ? 1 : !strncmp(l, "Ports:", 6) ? 2 : 0;
      if (!strncmp(l, "Active Profile: ", 16)) snprintf(active, sizeof active, "%s", l + 16);
      o = NULL;
    } else if (sec == 0 && tabs == 2 && !strncmp(card, "bluez_card.", 11) && !strncmp(l, "device.description = \"", 22) && sound_nbts < 8) {
      BtOut *b = &sound_bts[sound_nbts++];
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
      if (!p || sound_nouts >= 24 || strncmp(card, "alsa_card.", 10) || strstr(l, "input")) continue;
      o = &sound_outs[sound_nouts++];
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
  for (int i = 0; i < sound_nouts; i++)
    if (sound_outs[i].tv[0] && sound_outs[i].active && !strcmp(sound_outs[i].port, d->port) && strstr(d->name, sound_outs[i].card + 10)) return sound_outs[i].tv;
  return NULL;
}
/* cambia el perfil de la tarjeta y deja esa salida como predeterminada */
/* Requests are independent. Drop late replies after closing or changing devices. */
static uintptr_t audio_epoch;
static char *audio_data[4];
static int audio_level[3];
void audio_clear(void) {
  audio_epoch += 4;
  audio_level[1] = audio_level[2] = -1;
  for (int i = 0; i < 4; i++) { free(audio_data[i]); audio_data[i] = NULL; }
}
static void audio_reply(const char *out, int st, void *token) {
  uintptr_t id = (uintptr_t)token;
  if (id / 4 != audio_epoch / 4 || !P.open || P.kind != PANE_VOL) return;
  free(audio_data[id % 4]);
  audio_data[id % 4] = strdup(out);
  if (audio_data[0] && audio_data[1] && audio_data[2]) pane_rebuild();
}
static void audio_request(int i) {
  const char *types[] = {NULL, "sinks", "sources", "cards"};
  const char *v[] = {"env", "LC_ALL=C", "pactl", i ? "list" : "info", types[i], NULL};
  capture(v, audio_reply, (void *)(audio_epoch + i));
}
void audio_refresh(void) {
  audio_clear();
  for (int i = 0; i < 3; i++) audio_request(i);
}
static void audio_changed(const char *out, int st, void *data) {
  bar_refresh_volume();
  if (P.open && P.kind == PANE_VOL) { audio_refresh(); pane_rebuild(); }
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
void sound_rows(void) {
  Dev d[16];
  if (!audio_data[0] || !audio_data[1] || !audio_data[2]) {
    row_add(R_TEXT, 0, "Loading audio devices…", NULL);
    return;
  }
  int n = pactl_list(audio_data[1], d, 16);
  char *def = pactl_default(audio_data[0], "Default Sink: ");
  /* "pactl list cards" es lo mas pesado: solo con la lista abierta o si el sonido va por HDMI (nombre de la tele) */
  sound_nouts = sound_nbts = 0;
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
  Row *h = row_add(R_HEAD, 4, di < 0 ? "No output device" : tv ? tv : d[di].desc[0] ? d[di].desc : d[di].name, NULL);
  h->on = P.expand;
  if (P.expand) {
    int shown = 0;
    for (int i = 0; i < n; i++) {
      const char *t = tv_of(&d[i]);
      Row *r = row_add(R_CHOICE, 200 + i, t ? t : d[i].desc[0] ? d[i].desc : d[i].name, t ? d[i].desc : NULL);
      r->on = i == di;
      snprintf(r->data, sizeof r->data, "%s", d[i].name);
      shown++;
    }
    for (int i = 0; i < sound_nouts; i++) {
      Out *o = &sound_outs[i];
      if (o->active || !o->usable || !o->profile[0]) continue;
      row_add(R_CHOICE, 400 + i, o->tv[0] ? o->tv : o->label, o->tv[0] ? o->label : "Click to use this output");
      shown++;
    }
    for (int i = 0; i < sound_nbts; i++) { /* audifono conectado sin salida de audio: se ofrece igual */
      bool has = false;
      for (int k = 0; k < n; k++) if (!strncmp(d[k].name, "bluez_output.", 13) && strstr(d[k].name, sound_bts[i].addr)) has = true;
      if (has) continue;
      row_add(R_CHOICE, 500 + i, sound_bts[i].desc, "Bluetooth · click to use");
      shown++;
    }
    if (!shown) row_add(R_TEXT, 0, "No devices", NULL);
    row_add(R_SEP, 0, NULL, NULL);
  }
  Row *s = row_add(R_SLIDER, 1, NULL, NULL);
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
  row_add(R_SEP, 0, NULL, NULL);
  Row *hm = row_add(R_HEAD, 5, di < 0 || mon ? "No microphone" : d[di].desc[0] ? d[di].desc : d[di].name, NULL);
  hm->on = P.expand_in;
  if (P.expand_in) {
    int shown = 0;
    for (int i = 0; i < n; i++) {
      size_t L = strlen(d[i].name);
      if (L > 8 && !strcmp(d[i].name + L - 8, ".monitor")) continue; /* no son microfonos */
      Row *r = row_add(R_CHOICE, 300 + i, d[i].desc[0] ? d[i].desc : d[i].name, NULL);
      r->on = i == di;
      snprintf(r->data, sizeof r->data, "%s", d[i].name);
      shown++;
    }
    if (!shown) row_add(R_TEXT, 0, "No microphones", NULL);
    row_add(R_SEP, 0, NULL, NULL);
  }
  if (di >= 0 && !mon) {
    Row *m = row_add(R_SLIDER, 2, NULL, NULL);
    m->val = d[di].vol;
    m->muted = d[di].mute;
    if (audio_level[2] >= 0) { m->val = audio_level[2]; m->muted = false; }
    snprintf(m->icon, sizeof m->icon, "%s", m->muted ? "microphone-sensitivity-muted-symbolic" : "audio-input-microphone-symbolic");
  }
  if (P.status[0]) row_add(R_TEXT, 0, P.status, NULL);
  row_add(R_LINK, 3, "Volume mixer", NULL);
}
/* arrastrar manda muchos valores: solo un pactl a la vez y al final siempre el ultimo */
static int vol_want[3] = {-1, -1, -1};
bool vol_unmute[3];
static bool vol_busy[3];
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
void sound_set(int id, int v) {
  if (id == 1 || id == 2) audio_level[id] = v;
  vol_want[id] = v;
  if (!vol_busy[id]) vol_send(id);
}
static void mixer_closed(int st, void *u) {
  bar_refresh_volume();
  if (P.open && P.kind == PANE_VOL) { audio_refresh(); pane_rebuild(); }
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
  if (P.open && P.kind == PANE_VOL) { P.status[0] = 0; audio_refresh(); pane_rebuild(); }
}
void sound_act(Row *r, int part) {
  if ((r->id == 1 || r->id == 2) && part == 1) { /* icono: silenciar */
    const char *a[] = {"pactl", r->id == 1 ? "set-sink-mute" : "set-source-mute", r->id == 1 ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@", "toggle", NULL};
    capture(a, audio_changed, NULL);
  } else if (r->id == 3) {
    open_mixer();
  } else if (r->id == 4 || r->id == 5) {
    if (r->id == 4) P.expand = !P.expand;
    else P.expand_in = !P.expand_in;
    pane_rebuild();
  } else if (r->id >= 500 && r->id - 500 < sound_nbts) {
    P.expand = false;
    snprintf(P.status, sizeof P.status, "Connecting audio...");
    surf_dirty(&P.surf);
    bt_audio_use(sound_bts[r->id - 500].addr, bt_audio_done);
  } else if (r->id >= 400 && r->id - 400 < sound_nouts) {
    Out o = sound_outs[r->id - 400];
    P.expand = false;
    use_output(&o);
  } else if (r->id >= 200 && r->id < 400 && r->data[0]) {
    P.expand = P.expand_in = false;
    const char *a[] = {"pactl", r->id < 300 ? "set-default-sink" : "set-default-source", r->data, NULL};
    capture(a, audio_changed, NULL);
  }
}
