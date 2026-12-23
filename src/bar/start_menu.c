/* bar/start_menu.c: menu del clic derecho en Inicio (Win+X) y en la barra vacia; abrir Settings */
#include "bar/bar.h"

/* Settings: si ya esta abierto se trae al frente; si no, se abre en la pagina pedida */
void open_settings(const char *page) {
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->app_id && !strcmp(w->app_id, "labwc-settings")) { win_activate(w); return; }
  char *bin = path_join(G.cfg, "bin/labwc-settings");
  const char *v[] = {bin, page, NULL};
  spawn(v, -1);
  free(bin);
}
static int vol_later(sd_event_source *e, uint64_t t, void *u) { bar_refresh_volume(); return 0; }
static void run_in_term(const char *cmd) { const char *v[] = {term_path, "-e", "sh", "-c", cmd, NULL}; spawn(v, -1); }
void start_context_action(int id, void *u) {
  switch (id) {
  case X_SETTINGS: open_settings(NULL); break;
  case X_SYSTEM: open_settings("About"); break;
  case X_POWER: open_settings("Power"); break;
  case X_DISPLAY: open_settings("Display"); break;
  case X_TASKBAR: open_settings("Taskbar"); break;
  case X_NET: shell_command("pane net"); break;
  case X_TERM: { const char *v[] = {term_path, NULL}; spawn(v, -1); break; }
  case X_ADMIN: run_in_term("sudo -i || { echo; echo 'Enter para cerrar'; read x; }"); break;
  case X_TASKS: run_in_term("command -v btop >/dev/null && exec btop || exec top"); break;
  case X_FILES: { char *p = path_join(G.cfg, "files"); const char *v[] = {p, NULL}; spawn(v, -1); free(p); break; }
  case X_SEARCH: launcher_toggle(L_APPS, false); break;
  case X_LOCK: { char *p = path_join(G.cfg, "lock"); const char *v[] = {p, NULL}; spawn(v, -1); free(p); break; }
  case X_SLEEP: power_do("suspend"); break;
  case X_HIB: power_do("hibernate"); break;
  case X_LOGOUT: { const char *v[] = {"labwc", "--exit", NULL}; spawn(v, -1); break; }
  case X_REBOOT: { const char *v[] = {"systemctl", "reboot", NULL}; spawn(v, -1); break; }
  case X_OFF: { const char *v[] = {"systemctl", "poweroff", NULL}; spawn(v, -1); break; }
  case X_DESK: show_desktop(); break;
  /* menus del clic derecho de los iconos de la derecha */
  case X_BATPCT: settings_set("bar", "battery_percent", S.bat_pct ? "false" : "true"); break;
  case X_NETRESET: spawn_sh("nmcli networking off && sleep 2 && nmcli networking on"); break;
  case X_MIXER: spawn_sh("command -v pavucontrol >/dev/null && exec pavucontrol -t 1; exec pwvucontrol"); break; /* apps: pestana Reproduccion */
  case X_SOUND: open_settings("Sound"); break;
  case X_MUTE: { const char *v[] = {"pactl", "set-sink-mute", "@DEFAULT_SINK@", "toggle", NULL}; spawn(v, -1); timer_after(200, vol_later, NULL); break; }
  case X_BTSET: open_settings("Bluetooth"); break;
  case X_NETSET: open_settings("Network"); break;
  case X_DATE: open_settings("Date & time"); break;
  case X_KBD: open_settings("Keyboard & mouse"); break;
  case X_CLK24: settings_set("bar", "clock_24h", S.clock24 ? "false" : "true"); break;
  case X_CLKDATE: settings_set("bar", "show_date", S.show_date ? "false" : "true"); break;
  case X_DND: notif_dnd_toggle(); break;
  case X_CLEAR: notif_clear_all(); break;
  default:
    if (id >= X_HIDEM0 && id < X_HIDEM0 + 5) {
      static const char *const k[] = {"meter_ram", "meter_cpu", "meter_net", "meter_temp", "meter_freq"};
      settings_set("bar", k[id - X_HIDEM0], "false");
    }
  }
}
void start_context_menu(Surf *bar, int x, int w) { /* como Win+X en Windows, con lo que hay aqui */
  MItem *it = calloc(32, sizeof *it);
  int n = 0;
  it[n++] = MI("Settings", X_SETTINGS);
  it[n++] = MI("System", X_SYSTEM);
  it[n++] = MI("Power options", X_POWER);
  it[n++] = MI("Display", X_DISPLAY);
  it[n++] = MI("Network connections", X_NET);
  it[n++] = MSEP;
  it[n++] = MI("Terminal", X_TERM);
  it[n++] = MI("Terminal (admin)", X_ADMIN);
  it[n++] = MI("Task Manager", X_TASKS);
  it[n++] = MI("File Explorer", X_FILES);
  it[n++] = MI("Search", X_SEARCH);
  it[n++] = MSEP;
  it[n++] = (MItem){strdup("Shut down or sign out"), 0, true, .submenu = true};
  it[n++] = (MItem){strdup("Lock"), X_LOCK, true, .indent = 1};
  it[n++] = (MItem){strdup("Sleep"), X_SLEEP, true, .indent = 1};
  if (can_hibernate()) it[n++] = (MItem){strdup("Hibernate"), X_HIB, true, .indent = 1};
  it[n++] = (MItem){strdup("Sign out"), X_LOGOUT, true, .indent = 1};
  it[n++] = (MItem){strdup("Restart"), X_REBOOT, true, .indent = 1};
  it[n++] = (MItem){strdup("Shut down"), X_OFF, true, .indent = 1};
  it[n++] = MSEP;
  it[n++] = MI("Desktop", X_DESK);
  menu_show(bar, x, w, it, n, start_context_action, NULL, NULL);
}
void bar_context_menu(Surf *bar, int x) { /* clic derecho en una parte vacia de la barra */
  MItem *it = calloc(5, sizeof *it);
  int n = 0;
  it[n++] = MI("Show the desktop", X_DESK);
  it[n++] = MSEP;
  it[n++] = MI("Task Manager", X_TASKS);
  it[n++] = MSEP;
  it[n++] = MI("Taskbar settings", X_TASKBAR);
  menu_show(bar, x, 1, it, n, start_context_action, NULL, NULL);
}
