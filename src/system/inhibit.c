/* system/inhibit.c: no bloquear mientras algo se reproduce (ScreenSaver, portal, MPRIS) */
#include "system/system.h"

/* ¿Hay algo reproduciendose? Apps que piden no bloquear (org.freedesktop.ScreenSaver) o un reproductor
 * MPRIS en "Playing" (Firefox, Chrome, mpv, Spotify...). Solo se pregunta al cumplirse el tiempo. */
typedef struct Hold { struct Hold *next; uint32_t cookie; char *owner; bool sound; } Hold; /* sound: solo suena, la pantalla se puede apagar */
static Hold *holds;
static uint32_t next_cookie = 1;
/* wait: el nivel que importa; los reproductores solo cuentan como sonido y no se les pregunta si no hace falta */
int media_playing(int wait) { /* MEDIA_VIDEO: que no se apague la pantalla; MEDIA_SOUND: solo suena algo */
  int level = 0;
  for (Hold *h = holds; h; h = h->next) level = MAX(level, h->sound ? MEDIA_SOUND : MEDIA_VIDEO);
  if (level || wait == MEDIA_VIDEO || !G.user) return level;
  char **names = NULL;
  bool playing = false;
  if (sd_bus_list_names(G.user, &names, NULL) < 0) return 0;
  for (char **n = names; n && *n; n++) {
    if (!playing && !strncmp(*n, "org.mpris.MediaPlayer2.", 23) && strcmp(*n, "org.mpris.MediaPlayer2.playerctld")) {
      char *st = NULL;
      if (sd_bus_get_property_string(G.user, *n, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "PlaybackStatus", NULL, &st) >= 0)
        playing = st && !strcmp(st, "Playing");
      free(st);
    }
    free(*n);
  }
  free(names);
  return playing ? MEDIA_SOUND : 0;
}
static int m_inhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  Hold *h = calloc(1, sizeof *h);
  const char *app = "", *why = "";
  sd_bus_message_read(m, "ss", &app, &why);
  h->sound = strcasestr(why, "audio") && !strcasestr(why, "video"); /* Firefox "audio-playing", Chrome "Playing audio" */
  h->cookie = next_cookie++;
  h->owner = strdup(sd_bus_message_get_sender(m) ? sd_bus_message_get_sender(m) : "");
  h->next = holds; holds = h;
  return sd_bus_reply_method_return(m, "u", h->cookie);
}
static void hold_drop(bool (*match)(Hold *, const void *), const void *k) {
  for (Hold **p = &holds; *p;)
    if (match(*p, k)) { Hold *h = *p; *p = h->next; free(h->owner); free(h); }
    else p = &(*p)->next;
}
static bool by_cookie(Hold *h, const void *k) { return h->cookie == *(const uint32_t *)k; }
static bool by_owner(Hold *h, const void *k) { return !strcmp(h->owner, k); }
static int m_uninhibit(sd_bus_message *m, void *u, sd_bus_error *e) {
  uint32_t c = 0;
  sd_bus_message_read(m, "u", &c);
  hold_drop(by_cookie, &c);
  return sd_bus_reply_method_return(m, "");
}
static int name_gone(sd_bus_message *m, void *u, sd_bus_error *e) { /* la app se cerro sin avisar */
  const char *n = NULL, *old = NULL, *nw = NULL;
  if (holds && sd_bus_message_read(m, "sss", &n, &old, &nw) > 0 && nw && !*nw) hold_drop(by_owner, n);
  return 0;
}
static const sd_bus_vtable SS_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Inhibit", "ss", "u", m_inhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("UnInhibit", "u", "", m_uninhibit, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
/* "Mostrar en la carpeta" de navegadores y descargas (FileManager1): sin esto DBus arranca Dolphin.
 * Solo vive lo que vive la barra, asi que KDE no cambia. Se abre con el gestor de archivos predeterminado. */
static int m_show_folder(sd_bus_message *m, void *u, sd_bus_error *e) {
  bool items = !strcmp(sd_bus_message_get_member(m), "ShowItems"); /* archivos: se abre su carpeta */
  char **uris = NULL;
  if (sd_bus_message_read_strv(m, &uris) >= 0 && uris)
    for (int i = 0; uris[i]; i++) {
      char *s = items ? strrchr(uris[i], '/') : NULL;
      if (s && s > uris[i] && s[-1] != '/') *s = 0;
      if (!i) {
        char *bin = path_join(G.cfg, "files");
        const char *v[] = {bin, uris[0], NULL};
        spawn(v, -1);
        free(bin);
      }
      free(uris[i]);
    }
  free(uris);
  return sd_bus_reply_method_return(m, "");
}
static const sd_bus_vtable FM_VT[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("ShowFolders", "ass", "", m_show_folder, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItems", "ass", "", m_show_folder, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ShowItemProperties", "ass", "", m_show_folder, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END};
void screensaver_init(void) {
  if (!G.user) return;
  sd_bus_add_object_vtable(G.user, NULL, "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", SS_VT, NULL);
  sd_bus_add_object_vtable(G.user, NULL, "/ScreenSaver", "org.freedesktop.ScreenSaver", SS_VT, NULL);
  sd_bus_request_name_async(G.user, NULL, "org.freedesktop.ScreenSaver", SD_BUS_NAME_QUEUE, name_reply, NULL);
  sd_bus_add_object_vtable(G.user, NULL, "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", FM_VT, NULL);
  sd_bus_request_name_async(G.user, NULL, "org.freedesktop.FileManager1", SD_BUS_NAME_QUEUE, name_reply, NULL);
  sd_bus_match_signal(G.user, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", name_gone, NULL);
}
