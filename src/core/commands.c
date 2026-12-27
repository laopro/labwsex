/* core/commands.c: ordenes de fuera: "labwc-msg ORDEN" (atajos de rc.xml, menu.xml, apply, Thunar) llega por $XDG_RUNTIME_DIR/labwc-shell.fifo */
#include "core/core.h"

static void c_reload(const char *a) { if (!lock_active() && !getenv("LABWC_SHELL_NO_RESTART")) sd_event_exit(G.ev, 75); }
static void c_undo(const char *a) { undo_step(false); }
static void c_redo(const char *a) { undo_step(true); }
static void c_lock(const char *a) { lock_now(); }
static void c_power_key(const char *a) { power_key(); }
static void c_layout(const char *a) { bar_layout_changed(); }
static void c_volume(const char *a) { bar_refresh_volume(); }
static void c_bars(const char *a) { bars_rebuild(); }
static void c_task(const char *a) { bar_task_key(atoi(a) - 1); }
static void c_up(const char *a) { win_up_key(); }
static void c_alttab(const char *a) { win_alttab_key(); }
static void c_close_window(const char *a) { win_close_key(); }
static void c_showdesk(const char *a) { show_desktop(); }
static void c_pane(const char *a) { snip_close(); launcher_close(); menu_close(); bar_pane_key(a); }
static void c_snip(const char *a) { snip_start(); }
static void c_menu(const char *a) { launcher_toggle(L_APPS, true); }
static void c_start(const char *a) { launcher_toggle(L_APPS, false); }
static void c_start_menu(const char *a) { launcher_close(); bar_start_menu_key(); }
static void c_settings(const char *a) { open_settings(NULL); }
static void c_settings_page(const char *a) { open_settings(a); }
static void c_shutdown(const char *a) { launcher_toggle(L_SHUTDOWN, false); }
static void c_grab_keys(const char *a) { labwc_do(DO_KEYS); }
static void c_clip(const char *a) { launcher_toggle(L_CLIP, false); }

/* orden nueva = una linea aqui. args: lleva algo despues ("task 3") */
static const struct { const char *name; void (*fn)(const char *arg); bool args; } COMMANDS[] = {
    {"menu", c_menu},           /* tecla Win: cierra si habia algo abierto */
    {"start", c_start},         /* boton de Inicio */
    {"start-menu", c_start_menu}, /* Win+X */
    {"settings", c_settings}, {"settings", c_settings_page, true}, /* Win+I; con el nombre de una pagina */
    {"shutdown", c_shutdown},
    {"close-window", c_close_window}, /* Alt+F4 */
    {"clip", c_clip},           /* Win+V */
    {"snip", c_snip},           /* Win+Shift+S */
    {"lock", c_lock},           /* Win+L */
    {"powerkey", c_power_key},  /* boton de encendido */
    {"task", c_task, true},     /* Win+1..9 */
    {"pane", c_pane, true},     /* bat net bt vol notif cal proj lang tray */
    {"bt", bt_command, true},   /* de Settings: add; pair, connect, disconnect y forget con la ruta de BlueZ */
    {"up", c_up},               /* Win+Arriba */
    {"alttab", c_alttab},
    {"grab-keys", c_grab_keys}, /* de Settings: la ventana con el foco recibe tambien los atajos, para elegir uno */
    {"showdesk", c_showdesk},   /* Win+D */
    {"osd", bar_osd, true},     /* teclas de volumen, microfono y brillo */
    {"volume", c_volume},       /* el volumen cambio fuera de la barra */
    {"layout", c_layout},       /* Win+Espacio: cambio el idioma del teclado */
    {"desk", desk_command, true}, /* new-folder new-text paste sort-name sort-size sort-type sort-date */
    {"undo", c_undo}, {"redo", c_redo}, /* Ctrl+Z / Ctrl+Y en Thunar */
    {"fm", undo_fm, true},      /* Thunar: commit, undone */
    {"bar-space", c_bars},      /* apply cambio el margen de rc.xml */
    {"reload-shell", c_reload},
};
bool popups_close(void) {
  bool any = snip_open() || pane_open() || tray_box_open() || launcher_open() || menu_is_open();
  snip_close(); pane_close(); tray_box_close(); launcher_close(); menu_close();
  return any;
}
void shell_command(const char *what) {
  size_t n = strcspn(what, " ");
  for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; i++)
    if (strlen(COMMANDS[i].name) == n && !strncmp(what, COMMANDS[i].name, n) && COMMANDS[i].args == !!what[n]) {
      COMMANDS[i].fn(what[n] ? what + n + 1 : "");
      return;
    }
  popups_close(); /* "close" u orden desconocida */
}

static int on_fifo(sd_event_source *s, int fd, uint32_t rev, void *u) {
  static char acc[256];
  static size_t n;
  char b[128];
  ssize_t k;
  while ((k = read(fd, b, sizeof b)) > 0)
    for (ssize_t i = 0; i < k; i++) {
      if (b[i] == '\n') { acc[n] = 0; if (n) shell_command(acc); n = 0; }
      else if (n < sizeof acc - 1) acc[n++] = b[i];
    }
  return 0;
}
void fifo_init(void) {
  char *p = path_join(G.rt, "labwc-shell.fifo");
  unlink(p);
  if (!mkfifo(p, 0600)) {
    int fd = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC); /* RDWR: nunca se queda sin lector */
    if (fd >= 0) sd_event_add_io(G.ev, NULL, fd, EPOLLIN, on_fifo, NULL);
  }
  free(p);
}
