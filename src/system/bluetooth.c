/* system/bluetooth.c: Bluetooth (BlueZ): que hay y como esta, buscar, emparejar, conectar, olvidar, prenderlo y que el audio quede conectado */
#include "shell.h"
#include "system/rfkill.h"

/* Una sola copia de lo que dice BlueZ, para la barra y el panel. Se vuelve a pedir cuando avisa de un cambio; sin cambios no hace nada.
 * Nada espera a BlueZ: mientras empareja le pregunta cosas a nuestro agente (bt_agent.c) y hay que contestarle. */
struct Bt bt = {.on = -1};

/* Un trabajo por aparato: dos a la vez no se estorban, y lo que pidas de uno cancela lo que tuviera pendiente */
enum { J_AUDIO = BT_FORGET + 1, J_AGAIN, J_SILENT }; /* esperar el audio; reconectar para que llegue; se quedo sin el */
typedef struct Job { struct Job *next; char path[128], name[96]; int what, tries, rounds; sd_event_source *t; sd_bus_slot *call; } Job;
static Job *jobs;

static BtDev *dev_in(BtDev *v, int n, const char *path) {
  for (int i = 0; i < n; i++) if (!strcmp(v[i].path, path)) return &v[i];
  return NULL;
}
static BtDev *dev_of(const char *path) { return dev_in(bt.dev, bt.n, path); }
static Job *job_of(const char *path) {
  Job *j = jobs;
  while (j && strcmp(j->path, path)) j = j->next;
  return j;
}
static void job_end(Job *j) {
  Job **p = &jobs;
  while (*p != j) p = &(*p)->next;
  *p = j->next;
  sd_event_source_disable_unref(j->t);
  sd_bus_slot_unref(j->call);
  free(j);
  bt_pane_changed();
}
static Job *job_new(const char *path, int what) {
  Job *j = job_of(path);
  BtDev *d = dev_of(path);
  if (j) job_end(j);
  j = calloc(1, sizeof *j);
  snprintf(j->path, sizeof j->path, "%s", path);
  snprintf(j->name, sizeof j->name, "%s", d ? d->name : "Bluetooth");
  j->what = what;
  j->next = jobs;
  return jobs = j;
}
static void job_call(Job *j, const char *iface, const char *method, sd_bus_message_handler_t done) {
  sd_bus_message *m = NULL;
  bool forget = j->what == BT_FORGET;
  j->call = sd_bus_slot_unref(j->call);
  if (sd_bus_message_new_method_call(G.sys, &m, "org.bluez", forget ? bt.adapter : j->path, iface, method) < 0) return;
  if (forget) sd_bus_message_append(m, "o", j->path);
  sd_bus_call_async(G.sys, &j->call, m, done, j, 60 * 1000000ULL); /* emparejar puede tardar */
  sd_bus_message_unref(m);
}
static void job_later(Job *j, int ms, sd_event_time_handler_t fn) {
  sd_event_source_disable_unref(j->t);
  j->t = timer_after(ms, fn, j);
}
static void tell(const char *name, const char *text) { /* en el panel si esta abierto; si no, como aviso */
  char line[192];
  snprintf(line, sizeof line, "%s: %s", name, text);
  if (!bt_pane_say(line)) notify_local("Bluetooth", "bluetooth", name, text);
}
static void fail(Job *j, const char *text) { tell(j->name, text); job_end(j); }

const char *bt_doing(const char *path) {
  static const char *const SAY[] = {[BT_PAIR] = "Pairing…", [BT_CONNECT] = "Connecting…", [BT_DISCONNECT] = "Disconnecting…", [BT_FORGET] = "Removing…",
                                    [J_AUDIO] = "Connecting the sound…", [J_AGAIN] = "Connecting the sound…", [J_SILENT] = "Connected without sound"};
  Job *j = job_of(path);
  BtDev *d = dev_of(path);
  if (!j || (j->what == J_AUDIO && d && (!d->sink || d->audio))) return NULL;
  return SAY[j->what == J_AGAIN && d && !d->sink ? BT_CONNECT : j->what]; /* un raton o un telefono no traen sonido */
}
bool bt_pairing(const char *path) { Job *j = job_of(path); return j && j->what == BT_PAIR; }
bool bt_known(const char *path) { BtDev *d = dev_of(path); return bt_pairing(path) || (d && d->paired); }
bool bt_no_screen(const char *path) { BtDev *d = dev_of(path); return d && !strncmp(d->icon, "audio-head", 10); }
void bt_code(const char *path, const char *text) { Job *j = job_of(path); if (j) tell(j->name, text); }

/* ---------- audio ----------
 * WirePlumber y BlueZ conectan el audio solos, pero algunos audifonos (Redmi Buds) se quedan "a medias": conectados y sin audio.
 * Si en 10 s no llega, se desconecta y se vuelve a conectar, dos veces como mucho. */
static void job_connect(Job *j);
static int again(sd_event_source *s, uint64_t t, void *u) { job_connect(u); return 0; }
static int cut(sd_bus_message *m, void *u, sd_bus_error *e) { job_later(u, 3000, again); return 0; }
static int audio_late(sd_event_source *s, uint64_t t, void *u) {
  Job *j = u;
  BtDev *d = dev_of(j->path);
  if (!d || !d->connected || !d->sink || d->audio) { job_end(j); return 0; }
  if (j->rounds++ >= 2) {
    j->what = J_SILENT; /* se queda hasta que se desconecte: no insistir */
    tell(j->name, "Connected without sound. Turn it off and on, or put it in its case and take it out, and try again");
    bt_pane_changed();
    return 0;
  }
  j->what = J_AGAIN;
  j->tries = 0;
  job_call(j, "org.bluez.Device1", "Disconnect", cut);
  bt_pane_changed();
  return 0;
}
static void audio_wait(Job *j) { j->what = J_AUDIO; job_later(j, 10000, audio_late); bt_pane_changed(); }
static void audio_ready(const char *out, int st, void *path) {
  BtDev *d = dev_of(path);
  bool ok = !strncmp(out, "ok", 2);
  if (ok) bar_refresh_volume();
  if (d && d->connected) tell(d->name, ok ? "Connected and ready to use" : "Connected, but its sound output did not appear");
  free(path);
}
static void audio_use(const BtDev *d) { bt_audio_use(strstr(d->path, "/dev_") + 5, audio_ready, strdup(d->path)); }

/* ---------- conectar y emparejar ---------- */
static int connected(sd_bus_message *m, void *u, sd_bus_error *e) {
  Job *j = u;
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (!err || sd_bus_error_has_name(err, "org.bluez.Error.AlreadyConnected")) { audio_wait(j); return 0; }
  const char *msg = err->message ? err->message : "";
  if (strstr(msg, "key-missing") || strstr(err->name, "Authentication")) {
    fail(j, "The pairing is no longer valid. Remove it here and pair it again");
    return 0;
  }
  /* recien emparejados o recien desconectados muchos rechazan el primer intento. "timeout" es que no esta: ahi no se insiste */
  bool absent = strstr(msg, "timeout") || strstr(msg, "not-powered");
  if (++j->tries < 4 && (!absent || j->what == J_AGAIN)) job_later(j, 3000, again);
  else fail(j, "Couldn't connect. Is it on, nearby and not in use by another device?");
  return 0;
}
static void job_connect(Job *j) { job_call(j, "org.bluez.Device1", "Connect", connected); }
static int pair_again(sd_event_source *s, uint64_t t, void *u);
static void trust(Job *j) {
  bluez_set(j->path, "Device1", "Trusted", true, NULL); /* asi se reconecta solo la proxima vez */
  bt_pane_say(""); /* el codigo ya no hace falta */
  j->tries = 0;
}
/* ya hay clave, pero BlueZ se atoro preguntando que sabe hacer (Redmi Buds) y no contesta a Pair, o contesta con error: reconectar lo destraba */
static int pair_stuck(sd_event_source *s, uint64_t t, void *u) {
  Job *j = u;
  BtDev *d = dev_of(j->path);
  trust(j);
  if (d && d->audio) { job_end(j); return 0; }
  j->what = J_AGAIN;
  job_call(j, "org.bluez.Device1", "Disconnect", cut);
  bt_pane_changed();
  return 0;
}
static int paired(sd_bus_message *m, void *u, sd_bus_error *e) {
  Job *j = u;
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (err && sd_bus_error_has_name(err, "org.bluez.Error.InProgress") && ++j->tries < 4) { job_later(j, 3000, pair_again); return 0; }
  if (err && !sd_bus_error_has_name(err, "org.bluez.Error.AlreadyExists")) {
    if (dev_of(j->path) && dev_of(j->path)->paired) return pair_stuck(NULL, 0, j);
    if (!bt_no_screen(j->path) && (strstr(err->name, "Rejected") || strstr(err->name, "Canceled"))) fail(j, "It didn't accept the pairing. Try again and accept it there");
    else fail(j, "Couldn't pair. Put it in pairing mode (usually hold its button) and try again");
    return 0;
  }
  j->t = sd_event_source_disable_unref(j->t); /* pair_stuck */
  trust(j);
  j->what = BT_CONNECT;
  job_connect(j);
  bt_pane_changed();
  return 0;
}
static int pair_again(sd_event_source *s, uint64_t t, void *u) { job_call(u, "org.bluez.Device1", "Pair", paired); return 0; }
static int finished(sd_bus_message *m, void *u, sd_bus_error *e) { /* desconectar u olvidar */
  if (sd_bus_message_is_method_error(m, NULL) && !sd_bus_message_is_method_error(m, "org.bluez.Error.NotConnected")) fail(u, "Couldn't do it. Try again");
  else job_end(u);
  return 0;
}
void bt_do(int what, const char *path) {
  if (!G.sys || !dev_of(path)) return;
  Job *j = job_new(path, what);
  if (what == BT_PAIR || what == BT_CONNECT) bt_scan(false); /* buscar estorba */
  if (what == BT_PAIR) {
    bluez_set(bt.adapter, "Adapter1", "Pairable", true, NULL); /* sin esto BlueZ no guarda la clave y luego no reconecta */
    job_call(j, "org.bluez.Device1", "Pair", paired);
  } else if (what == BT_CONNECT) job_connect(j);
  else if (what == BT_DISCONNECT) job_call(j, "org.bluez.Device1", "Disconnect", finished);
  else job_call(j, "org.bluez.Adapter1", "RemoveDevice", finished);
  bt_pane_changed();
}
void bt_command(const char *a) { /* de Settings: "add" abre el panel buscando; pair, connect, disconnect o forget y la ruta de BlueZ */
  if (!strcmp(a, "add")) { if (pane_kind() != PANE_BT) bar_pane_key("bt"); bt_scan(true); return; }
  static const char *const WHAT[] = {[BT_PAIR] = "pair ", [BT_CONNECT] = "connect ", [BT_DISCONNECT] = "disconnect ", [BT_FORGET] = "forget "};
  for (int i = BT_PAIR; i <= BT_FORGET; i++) if (!strncmp(a, WHAT[i], strlen(WHAT[i]))) { bt_do(i, a + strlen(WHAT[i])); return; }
}

/* ---------- buscar ---------- */
static char scan_on[128]; /* el adaptador que esta buscando */
static sd_event_source *scan_t;
bool bt_scanning(void) { return *scan_on; }
static int scan_end(sd_event_source *s, uint64_t t, void *u) { bt_scan(false); return 0; }
static int scan_started(sd_bus_message *m, void *u, sd_bus_error *e) {
  if (!sd_bus_message_is_method_error(m, NULL) || !*scan_on) return 0;
  bt_scan(false);
  tell("Bluetooth", "Couldn't search. Turn Bluetooth off and on");
  return 0;
}
void bt_scan(bool on) {
  if (on == !!*scan_on || (on && bt.on != 1)) return;
  scan_t = sd_event_source_disable_unref(scan_t);
  if (on) {
    snprintf(scan_on, sizeof scan_on, "%s", bt.adapter);
    bluez(scan_on, "Adapter1", "StartDiscovery", scan_started, NULL, "");
    scan_t = timer_after(30000, scan_end, NULL);
  } else {
    bluez(scan_on, "Adapter1", "StopDiscovery", NULL, NULL, "");
    *scan_on = 0;
  }
  bt_pane_changed();
}

/* ---------- prender y apagar ---------- */
static void powered(int status, void *on) {
  if (status) tell("Bluetooth", on ? "Couldn't turn on Bluetooth" : "Couldn't turn off Bluetooth");
  bt_pane_changed();
}
void bt_power(bool on) {
  if (!on) { bt_scan(false); while (jobs) job_end(jobs); }
  const char *v[] = {"sh", "-c", on ? BT_ON : BT_OFF, NULL};
  wait_child(spawn(v, -1), powered, (void *)(intptr_t)on);
}

/* ---------- lo que dice BlueZ ---------- */
static bool has_uuid(sd_bus_message *m, bool *headset) { /* variante "as": ¿recibe audio (A2DP)?, ¿es auricular o manos libres? */
  bool sink = false;
  const char *id;
  if (sd_bus_message_enter_container(m, 'v', "as") <= 0) return false;
  sd_bus_message_enter_container(m, 'a', "s");
  while (sd_bus_message_read(m, "s", &id) > 0) {
    sink |= !strncmp(id, "0000110b", 8);
    *headset |= !strncmp(id, "0000111e", 8) || !strncmp(id, "00001108", 8);
  }
  sd_bus_message_exit_container(m);
  sd_bus_message_exit_container(m);
  return sink;
}
static void read_device(sd_bus_message *m, BtDev *d) {
  for (const char *k = NULL; bus_next(m, "sv", &k);) {
    if (!strcmp(k, "Alias")) bus_copy(m, d->name, sizeof d->name);
    else if (!strcmp(k, "Icon")) bus_copy(m, d->icon, sizeof d->icon);
    else if (!strcmp(k, "Paired") || !strcmp(k, "Bonded")) d->paired |= bus_int(m, "b", 0);
    else if (!strcmp(k, "Connected")) d->connected = bus_int(m, "b", 0);
    else if (!strcmp(k, "UUIDs")) d->sink = has_uuid(m, &d->headset);
  }
}
static bool under(const char *path, const char *parent) { size_t n = strlen(parent); return n && !strncmp(path, parent, n) && path[n] == '/'; }
static struct Bt read_all(sd_bus_message *m) {
  struct Bt now = {.on = -1};
  for (const char *path = NULL; bus_next(m, "oa{sa{sv}}", &path);)
    for (const char *ifc = NULL; bus_next(m, "sa{sv}", &ifc);) {
      if (!strcmp(ifc, "org.bluez.Adapter1")) { /* con varios, uno prendido */
        int on = 0;
        for (const char *k = NULL; bus_next(m, "sv", &k);) if (!strcmp(k, "Powered")) on = bus_int(m, "b", 0);
        if (on > now.on) { now.on = on; snprintf(now.adapter, sizeof now.adapter, "%s", path); }
      } else if (!strcmp(ifc, "org.bluez.Device1")) {
        now.dev = realloc(now.dev, (now.n + 1) * sizeof *now.dev);
        BtDev *d = memset(&now.dev[now.n++], 0, sizeof *d); /* memset: se comparan con memcmp */
        d->battery = -1;
        snprintf(d->path, sizeof d->path, "%s", path);
        read_device(m, d);
      }
    }
  int n = 0;
  for (int i = 0; i < now.n; i++) if (under(now.dev[i].path, now.adapter)) now.dev[n++] = now.dev[i];
  now.n = n;
  sd_bus_message_rewind(m, true);
  for (const char *path = NULL; bus_next(m, "oa{sa{sv}}", &path);)
    for (const char *ifc = NULL; bus_next(m, "sa{sv}", &ifc);) {
      bool bat = !strcmp(ifc, "org.bluez.Battery1"), audio = !strcmp(ifc, "org.bluez.MediaTransport1");
      for (int i = 0; (bat || audio) && i < n; i++) {
        if (audio && under(path, now.dev[i].path)) now.dev[i].audio = true;
        if (bat && !strcmp(path, now.dev[i].path))
          for (const char *k = NULL; bus_next(m, "sv", &k);) if (!strcmp(k, "Percentage")) now.dev[i].battery = bus_int(m, "y", -1);
      }
    }
  return now;
}
/* los que ya estaban, en su lugar, y los nuevos al final: una fila no se mueve justo cuando le vas a dar clic */
static void keep_order(const struct Bt *was) {
  int n = 0;
  for (int i = 0; i < was->n; i++) {
    BtDev *d = dev_of(was->dev[i].path), t;
    if (d) { t = bt.dev[n]; bt.dev[n++] = *d; *d = t; }
  }
}
/* lo que hay que hacer por cada cambio. first: la barra acaba de abrir, lo que ya sonaba se deja como esta */
static void follow(const struct Bt *was, bool first) {
  for (Job *j = jobs, *next; j; j = next) {
    next = j->next;
    BtDev *d = dev_of(j->path);
    if (!d || (!d->connected && (j->what == J_AUDIO || j->what == J_SILENT)) || (d->audio && j->what > BT_FORGET)) job_end(j);
    else if (j->what == BT_PAIR && d->paired) { /* mientras lleguen datos suyos, esperar. Los que no son audifonos pueden tardar mas sin estar atorados */
      BtDev *old = dev_in(was->dev, was->n, d->path);
      if (!j->t || !old || memcmp(old, d, sizeof *d)) job_later(j, bt_no_screen(d->path) ? 6000 : 20000, pair_stuck);
    }
  }
  for (int i = 0; i < bt.n; i++) {
    BtDev *d = &bt.dev[i], *old = dev_in(was->dev, was->n, d->path);
    if (!d->connected || !d->paired) continue;
    if (d->sink ? d->audio && !(old && old->audio) : d->headset && !(old && old->connected)) { if (!first) audio_use(d); }
    else if (d->sink && !d->audio && !job_of(d->path)) audio_wait(job_new(d->path, J_AUDIO));
  }
}
static sd_event_source *soon;
static sd_bus_slot *asking;
static int got(sd_bus_message *m, void *u, sd_bus_error *e) {
  static bool known;
  struct Bt was = bt;
  bool ok = !sd_bus_message_is_method_error(m, NULL);
  asking = sd_bus_slot_unref(asking);
  bt = ok ? read_all(m) : (struct Bt){.on = -1};
  if (bt.on != 1) { while (jobs) job_end(jobs); if (*scan_on) bt_scan(false); }
  keep_order(&was);
  follow(&was, !known);
  known |= ok;
  if (bt.on != was.on) bar_dirty_all();
  if (bt.on != was.on || bt.n != was.n || (bt.n && memcmp(bt.dev, was.dev, bt.n * sizeof *bt.dev))) bt_pane_changed();
  free(was.dev);
  return 0;
}
static int ask(sd_event_source *s, uint64_t t, void *u) {
  soon = sd_event_source_disable_unref(soon);
  sd_bus_slot_unref(asking); /* la respuesta anterior ya no sirve */
  asking = NULL;
  sd_bus_call_method_async(G.sys, &asking, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", got, NULL, "");
  return 0;
}
static void refresh(void) { if (!soon) soon = timer_after(200, ask, NULL); } /* juntar varios avisos seguidos */
static int changed(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *ifc = "";
  sd_bus_message_read(m, "s", &ifc);
  bool dev = !strcmp(ifc, "org.bluez.Device1"), hit = !strcmp(ifc, "org.bluez.Adapter1") || !strcmp(ifc, "org.bluez.Battery1");
  if (dev)
    for (const char *k = NULL; bus_next(m, "sv", &k);)
      hit |= !strcmp(k, "Connected") || !strcmp(k, "Paired") || !strcmp(k, "Bonded") || !strcmp(k, "UUIDs") || !strcmp(k, "Alias"); /* no la senal */
  if (hit) refresh();
  return 0;
}
static int objects(sd_bus_message *m, void *u, sd_bus_error *e) { refresh(); return 0; }
static int owner(sd_bus_message *m, void *u, sd_bus_error *e) { /* BlueZ arranco (hay que registrarse otra vez) o se fue */
  const char *name, *old, *now;
  if (sd_bus_message_read(m, "sss", &name, &old, &now) > 0 && *now) bt_agent();
  refresh();
  return 0;
}
void bluetooth_init(void) {
  if (!G.sys) return;
  sd_bus_match_signal(G.sys, NULL, "org.bluez", NULL, "org.freedesktop.DBus.Properties", "PropertiesChanged", changed, NULL);
  sd_bus_match_signal(G.sys, NULL, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", NULL, objects, NULL);
  sd_bus_add_match(G.sys, NULL, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", owner, NULL);
  bt_agent_init();
  bt_agent();
  refresh();
}
