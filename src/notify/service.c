/* notify/service.c: servicio org.freedesktop.Notifications (D-Bus) */
#include "notify/notify.h"

static void read_hints(sd_bus_message *m, Note *n, int *urgency) {
  sd_bus_message_enter_container(m, 'a', "{sv}");
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *k, *sig, *s;
    char t;
    sd_bus_message_read(m, "s", &k);
    sd_bus_message_peek_type(m, &t, &sig);
    if (!sig) sig = "";
    if ((!strcmp(k, "image-data") || !strcmp(k, "image_data") || !strcmp(k, "icon_data")) && !strcmp(sig, "(iiibiiay)")) {
      sd_bus_message_enter_container(m, 'v', sig);
      sd_bus_message_enter_container(m, 'r', "iiibiiay");
      int32_t w, h, stride, bits, ch;
      int alpha;
      const void *p;
      size_t len;
      uint8_t *raw;
      if (sd_bus_message_read(m, "iiibii", &w, &h, &stride, &alpha, &bits, &ch) > 0 &&
          sd_bus_message_read_array(m, 'y', &p, &len) > 0 && bits == 8 && (ch == 3 || ch == 4) &&
          w > 0 && w <= 2048 && h > 0 && h <= 2048 && stride >= w * ch && len <= (16u << 20) &&
          len >= (uint64_t)stride * (h - 1) + w * ch && (raw = malloc(len))) {
        memcpy(raw, p, len);
        free(n->raw);
        n->raw = raw;
        n->rw = w; n->rh = h; n->rstride = stride; n->rch = ch; n->ralpha = alpha && ch == 4;
      }
      sd_bus_message_exit_container(m);
      sd_bus_message_exit_container(m);
    } else if ((!strcmp(k, "image-path") || !strcmp(k, "image_path")) && !strcmp(sig, "s")) {
      sd_bus_message_enter_container(m, 'v', "s");
      sd_bus_message_read(m, "s", &s);
      if (s && *s) { free(n->icon); n->icon = strdup(s); }
      sd_bus_message_exit_container(m);
    } else if (!strcmp(k, "desktop-entry") && !strcmp(sig, "s")) {
      sd_bus_message_enter_container(m, 'v', "s");
      sd_bus_message_read(m, "s", &s);
      free(n->entry); n->entry = strdup(s);
      sd_bus_message_exit_container(m);
    } else if (!strcmp(k, "x-canonical-private-synchronous") && !strcmp(sig, "s")) {
      sd_bus_message_enter_container(m, 'v', "s");
      sd_bus_message_read(m, "s", &s);
      free(n->sync); n->sync = strdup(s);
      sd_bus_message_exit_container(m);
    } else if (!strcmp(k, "value") && (!strcmp(sig, "i") || !strcmp(sig, "u"))) {
      int32_t v;
      sd_bus_message_enter_container(m, 'v', sig);
      sd_bus_message_read_basic(m, sig[0], &v);
      n->value = v;
      sd_bus_message_exit_container(m);
    } else if (!strcmp(k, "urgency") && !strcmp(sig, "y")) {
      uint8_t u;
      sd_bus_message_enter_container(m, 'v', "y");
      sd_bus_message_read(m, "y", &u);
      *urgency = u;
      sd_bus_message_exit_container(m);
    } else sd_bus_message_skip(m, "v");
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
}
static int m_notify(sd_bus_message *m, void *u, sd_bus_error *e) {
  const char *app, *icon, *sum, *body;
  uint32_t replaces;
  int32_t timeout;
  int urgency = 1;
  if (sd_bus_message_read(m, "susss", &app, &replaces, &icon, &sum, &body) < 0) return -EINVAL;
  if (strlen(app) > 1024 || strlen(icon) > 4096 || strlen(sum) > 4096 || strlen(body) > 65536)
    return sd_bus_error_set_const(e, SD_BUS_ERROR_LIMITS_EXCEEDED, "Notification text is too large");
  Note *n = calloc(1, sizeof *n);
  if (!n) return -ENOMEM;
  n->value = -1;
  n->app = strdup(app); n->icon = strdup(icon); n->summary = text_plain(sum); n->body = text_plain(body);
  n->osd = !strcmp(app, "osd");
  sd_bus_message_enter_container(m, 'a', "s");
  const char *a;
  char **acts = NULL;
  int na = 0;
  while (sd_bus_message_read(m, "s", &a) > 0) {
    if (na == 64 || strlen(a) > 4096) {
      for (int i = 0; i < na; i++) free(acts[i]);
      free(acts); note_free(n);
      return sd_bus_error_set_const(e, SD_BUS_ERROR_LIMITS_EXCEEDED, "Too many or oversized notification actions");
    }
    acts = realloc(acts, sizeof(char *) * (na + 1));
    acts[na++] = strdup(a);
  }
  sd_bus_message_exit_container(m);
  n->actions = acts;
  n->nactions = na / 2;
  if (na % 2) free(acts[na - 1]);
  read_hints(m, n, &urgency);
  sd_bus_message_read(m, "i", &timeout);
  if (n->osd) { /* la barra toma el volumen del aviso: no hace falta preguntar al servidor de sonido */
    if (!strncmp(n->summary, "Volume ", 7)) bar_set_volume(atoi(n->summary + 7), 0);
    else if (!strcmp(n->summary, "Muted")) bar_set_volume(0, 1);
  }
  uint32_t id;
  if (!n->osd && (dnd_active() || app_muted(n->app))) { /* No molestar: solo al historial */
    id = n->id = replaces ? replaces : next_id++;
    history_add(n);
    note_free(n);
  } else {
    id = popup_show(n, replaces, timeout, urgency);
    if (!n->osd) history_add(n);
  }
  return sd_bus_reply_method_return(m, "u", id);
}
static int m_close(sd_bus_message *m, void *u, sd_bus_error *e) {
  uint32_t id;
  sd_bus_message_read(m, "u", &id);
  for (Note *n = notes; n; n = n->next)
    if (n->id == id) { note_close(n, 3); break; }
  return sd_bus_reply_method_return(m, "");
}
static int m_caps(sd_bus_message *m, void *u, sd_bus_error *e) {
  sd_bus_message *r;
  sd_bus_message_new_method_return(m, &r);
  sd_bus_message_append(r, "as", 5, "body", "actions", "icon-static", "persistence", "x-canonical-private-synchronous");
  int ret = sd_bus_send(NULL, r, NULL);
  sd_bus_message_unref(r);
  return ret;
}
static int m_info(sd_bus_message *m, void *u, sd_bus_error *e) {
  return sd_bus_reply_method_return(m, "ssss", "labwc-shell", "labwc", "1.0", "1.2");
}
const sd_bus_vtable NOTIF_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", m_notify, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", m_close, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", m_caps, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", m_info, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END};

/* si un aviso llego antes que nosotros, D-Bus pudo abrir mako o el de KDE: se cierran y nos quedamos el nombre */
int take_name(sd_event_source *src, uint64_t t, void *u) {
  static int tries;
  if (src) sd_event_source_unref(src);
  /* en la cola: en cuanto el otro suelte el nombre (se cierra o lo cerramos) pasa a ser nuestro solo */
  if (sd_bus_request_name(G.user, "org.freedesktop.Notifications", SD_BUS_NAME_QUEUE) > 0 || ++tries > 5) return 0;
  uint32_t pid = 0;
  sd_bus_message *r = NULL;
  if (sd_bus_call_method(G.user, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetConnectionUnixProcessID", NULL, &r, "s",
                         "org.freedesktop.Notifications") >= 0)
    sd_bus_message_read(r, "u", &pid);
  sd_bus_message_unref(r);
  if (pid > 1 && pid != (uint32_t)getpid()) {
    char p[64], comm[32] = "";
    snprintf(p, sizeof p, "/proc/%u/comm", pid);
    FILE *f = fopen(p, "re");
    if (f) { if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0; fclose(f); }
    if (!strcmp(comm, "mako") || strstr(comm, "plasma") || strstr(comm, "notif") || !strcmp(comm, "dunst") || !strcmp(comm, "swaync") || !strcmp(comm, "fnott")) kill(pid, SIGTERM);
  }
  timer_after(400, take_name, NULL);
  return 0;
}
