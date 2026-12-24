/* bar/context_menus.c: menus de clic derecho de Inicio (Win+X), de la barra vacia y de los iconos de la derecha; abrir Settings */
#include "bar/bar.h"

enum { X_SETTINGS = 1, X_SYSTEM, X_POWER, X_DISPLAY, X_TASKBAR, X_SOUND, X_BT, X_NET, X_DATE, X_KBD, X_NOTIF, X_PAGES, /* paginas de Settings */
       X_TERM, X_ADMIN, X_TASKS, X_FILES, X_SEARCH, X_DESK, X_BATPCT, X_NETRESET, X_MIXER, X_MUTE, X_CLK24, X_CLKDATE, X_DND, X_CLEAR,
       X_METER0, X_POWER0 = X_METER0 + NM };
static const char *const PAGE[X_PAGES] = {[X_SYSTEM] = "About", [X_POWER] = "Power", [X_DISPLAY] = "Display", [X_TASKBAR] = "Taskbar",
    [X_SOUND] = "Sound", [X_BT] = "Bluetooth", [X_NET] = "Network", [X_DATE] = "Date & time", [X_KBD] = "Keyboard & mouse", [X_NOTIF] = "Notifications"};

/* Settings: si ya esta abierto se trae al frente, y si se pidio una pagina se cambia a ella (settings/window.c) */
void open_settings(const char *page) {
  Win *w, *open = NULL;
  wl_list_for_each(w, &wins, link) if (w->app_id && !strcmp(w->app_id, "labwc-settings")) open = w;
  if (open) win_activate(open);
  if (open && !page) return;
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *v[] = {bin, page, NULL};
  spawn(v, -1);
  free(bin);
}
static void run_in_term(const char *cmd) { const char *v[] = {term_path, "-e", "sh", "-c", cmd, NULL}; spawn(v, -1); }
static void flip(const char *key, bool on) { settings_set("bar", key, on ? "false" : "true"); }
static void act(int id, void *u) {
  if (id < X_PAGES) { open_settings(PAGE[id]); return; }
  if (id >= X_POWER0) { power_do(POWER[id - X_POWER0].act); return; }
  if (id >= X_METER0) {
    static const char *const KEY[NM] = {"meter_ram", "meter_cpu", "meter_net", "meter_temp", "meter_freq"};
    flip(KEY[id - X_METER0], true);
    return;
  }
  switch (id) {
  case X_TERM: spawn((const char *[]){term_path, NULL}, -1); break;
  case X_ADMIN: run_in_term("sudo -i || { echo; echo 'Press Enter to close'; read x; }"); break;
  case X_TASKS: run_in_term("command -v btop >/dev/null && exec btop || exec top"); break;
  case X_FILES: { char *p = path_join(G.cfg, "files"); spawn((const char *[]){p, NULL}, -1); free(p); break; }
  case X_SEARCH: launcher_toggle(L_APPS, false); break;
  case X_DESK: show_desktop(); break;
  case X_BATPCT: flip("battery_percent", S.bat_pct); break;
  case X_CLK24: flip("clock_24h", S.clock24); break;
  case X_CLKDATE: flip("show_date", S.show_date); break;
  case X_NETRESET: spawn_sh("nmcli networking off && sleep 2 && nmcli networking on"); break;
  case X_MIXER: spawn_sh("command -v pavucontrol >/dev/null && exec pavucontrol -t 1; exec pwvucontrol"); break; /* apps: pestana Reproduccion */
  case X_MUTE: volume_mute(); break;
  case X_DND: notif_dnd_toggle(); break;
  case X_CLEAR: notify_clear(); break;
  }
}
#define MC(l, id, on) (MItem){strdup(l), id, true, .toggle = true, .checked = on}
void start_context_menu(Surf *bar, int x, int w) { /* Win+X de Windows, con lo que hay aqui */
  MItem v[] = {MI("Power Options", X_POWER), MI("System", X_SYSTEM), MI("Network Connections", X_NET), MI("Display", X_DISPLAY), MSEP,
               MI("Terminal", X_TERM), MI("Terminal (Admin)", X_ADMIN), MSEP,
               MI("Task Manager", X_TASKS), MI("Settings", X_SETTINGS), MI("File Explorer", X_FILES), MI("Search", X_SEARCH), MSEP,
               {strdup("Shut down or sign out"), 0, true, .submenu = true}};
  static const int ROWS[] = {P_LOCK, P_SIGN_OUT, P_SLEEP, P_HIBERNATE, P_SHUT_DOWN, P_RESTART};
  int n = sizeof v / sizeof *v, np = sizeof ROWS / sizeof *ROWS;
  MItem *it = calloc(n + np + 1, sizeof *it);
  memcpy(it, v, sizeof v);
  for (int i = 0; i < np; i++)
    if (ROWS[i] != P_HIBERNATE || can_hibernate()) it[n++] = (MItem){strdup(POWER[ROWS[i]].label), X_POWER0 + ROWS[i], true, .indent = 1};
  it[n++] = MI("Desktop", X_DESK);
  menu_show(bar, x, w, it, n, act, NULL, NULL);
}
static void show(Surf *bar, int x, int w, const MItem *v, int n) {
  MItem *it = malloc(n * sizeof *it);
  memcpy(it, v, n * sizeof *it);
  menu_show(bar, x, w, it, n, act, NULL, NULL);
}
#define SHOW(...) do { MItem v_[] = {__VA_ARGS__}; show(bar, x, w, v_, sizeof v_ / sizeof *v_); } while (0)
void power_menu(Surf *bar, int x, int w) { /* boton "Power" de la barra */
  MItem *it = calloc(P_N, sizeof *it);
  int n = 0;
  for (int i = 0; i < P_N; i++)
    if (i != P_HIBERNATE || can_hibernate()) it[n++] = (MItem){strdup(POWER[i].label), X_POWER0 + i, true, .icon = POWER[i].icon};
  menu_show(bar, x, w, it, n, act, NULL, NULL);
}
void status_menu(Surf *bar, int kind, int idx, int x, int w) { /* clic derecho en la barra: vacia (K_NONE) o en un icono de la derecha */
  switch (kind) {
  case K_NONE: SHOW(MI("Show the desktop", X_DESK), MSEP, MI("Task Manager", X_TASKS), MSEP, MI("Taskbar settings", X_TASKBAR)); break;
  case K_BAT: SHOW(MI("Power Options", X_POWER), MC("Show battery percentage", X_BATPCT, S.bat_pct)); break;
  case K_NET: SHOW(MI("Open Network settings", X_NET), MI("Restart network", X_NETRESET)); break;
  case K_VOL: SHOW(MI("Open Volume mixer", X_MIXER), MI("Open Sound settings", X_SOUND), MSEP, MC("Mute", X_MUTE, vol.muted)); break;
  case K_BT: SHOW(MI("Open Bluetooth settings", X_BT)); break;
  case K_LAYOUT: SHOW(MI("Keyboard settings", X_KBD)); break;
  case K_CLOCK:
    SHOW(MI("Adjust date/time", X_DATE), MSEP, MC("24-hour clock", X_CLK24, S.clock24), MC("Show date", X_CLKDATE, S.show_date), MSEP,
         MI("Task Manager", X_TASKS), MI("Taskbar settings", X_TASKBAR));
    break;
  case K_NOTIF:
    SHOW(MC("Do not disturb", X_DND, notif_dnd()), MI("Clear all notifications", X_CLEAR), MSEP, MI("Notification settings", X_NOTIF));
    break;
  case K_SYS: case K_TEMP: case K_FREQ: SHOW(MI("Task Manager", X_TASKS), MI("Hide this meter", X_METER0 + idx)); break;
  }
}
