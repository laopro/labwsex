#pragma once
#include "shell.h"

enum { K_NONE, K_START, K_TASK, K_PIN, K_METER, K_TRAY, K_DRIVES, K_NET, K_BT, K_VOL, K_LAYOUT, K_BAT, K_CLOCK, K_POWER, K_NOTIF, K_DESK, K_TRAYBOX, K_SYS, K_TEMP, K_FREQ, K_NKIND }; /* K_SYS: RAM, CPU y red juntas */
typedef struct { int x, w, kind, idx; } Hit;
typedef struct { Hit hit[96]; int n, hk, hi; } BarData;
/* ---------- ventanas ---------- */
typedef struct Win {
  struct wl_list link;
  struct zwlr_foreign_toplevel_handle_v1 *h;
  char *title, *app_id, *icon, *name; /* name: el de la app (.desktop), para el boton agrupado */
  char *desk; /* su archivo .desktop ("firefox.desktop"), para los anclados */
  struct wl_output *out; /* la ultima pantalla en la que entro */
  bool max, min, active, full;
  int hidden; /* mostrar escritorio: 1 estaba visible, 2 ademas activa */
  bool ontop;  /* puesta "siempre encima" desde la barra (labwc no lo informa) */
  bool chg;    /* cambio algo mas que el titulo desde el ultimo "done" */
  uint64_t act_ms, act_prev; /* cuando se activo: Alt+Tab desde el escritorio vuelve a la ultima usada */
} Win;
/* arrastrar un boton para reordenar; el clic izquierdo actua al soltar */
struct TaskDragState { Win *w; int x0, hx, hw, cx; bool moved; };
struct StatusDragState { int kind, x0, hx, hw, last; bool moved; };
struct GroupHoverState { Win *w; sd_event_source *t; bool in; Surf *bar; int x, wd; };
/* arrastrar un anclado (o una ventana de una app anclada) cambia el orden de los anclados */
struct PinDragState { int p, x0, hx, cx; bool moved; };
/* Tras activar una ventana arrastrando un archivo, el teclado no cambia hasta soltarlo (wlroots lo bloquea durante
 * el arrastre): se vuelve a pedir el foco cada poco hasta que ocurra algo mas (otra ventana activa, se cierra...). */
struct RefocusState { Win *w; sd_event_source *t; int left; bool seen; };
struct DndSpringState { Win *w; sd_event_source *t; };
/* ---------- apps ancladas a la barra (como Windows 10): ~/.config/labwc/taskbar-pins, un .desktop por linea ---------- */
typedef struct { char *id, *icon, *name; } TPin;
/* orden en la barra: cada anclada en su lugar (sus ventanas ahi, o el boton solo si esta cerrada) y luego las demas */
typedef struct { Win *w; int pin, idx; } Slot; /* idx: su numero en la lista de ventanas */
/* ---------- menu emergente ---------- */
/* Una lista de renglones; los que tienen "submenu" abren a un lado los que les siguen con mas sangria. */
typedef struct {
  Surf surf;
  MItem *items; /* copias de los renglones visibles (las etiquetas son de M.all) */
  int *map;     /* renglon visible -> indice en M.all */
  int n, hover, pressed;
} MList;
struct MenuState {
  MList top, sub;
  MItem *all;
  int nall, owner; /* owner: renglon de arriba cuyo submenu esta abierto (-1 ninguno) */
  MenuFn fn;
  void *data;
  void (*free_data)(void *);
  bool open, sub_open;
};
enum { X_SETTINGS = 1, X_SYSTEM, X_POWER, X_DISPLAY, X_NET, X_TERM, X_ADMIN, X_TASKS, X_FILES, X_SEARCH, X_LOCK, X_SLEEP, X_HIB,
       X_LOGOUT, X_REBOOT, X_OFF, X_DESK, X_TASKBAR,
       X_BATPCT, X_NETRESET, X_MIXER, X_SOUND, X_MUTE, X_BTSET, X_KBD, X_CLK24, X_CLKDATE, X_DND, X_CLEAR, X_NETSET, X_DATE, X_HIDEM0 };
#define MI(l, id) (MItem){strdup(l), id, true}
#define MSEP (MItem){strdup(""), 0, false, true}
/* ---------- recordar Wi-Fi, Bluetooth e idioma del teclado entre sesiones (~/.config/labwc/state) ---------- */
#define NMS "org.freedesktop.NetworkManager"
/* ---------- barritas de RAM, CPU y red: se leen cada 2 s de /proc solo si alguna esta encendida ---------- */
enum { NM = 5 };
/* globo con el valor exacto (como los de Windows): sale tras medio segundo sobre la barrita, sin tomar el raton */
struct TooltipState { Surf s; int i, x; Output *out; sd_event_source *t; char bat[64]; };
enum { TIP_BAT = 100 }; /* el globo de la bateria (los demas son los medidores) */
/* orden de Wi-Fi, Bluetooth, volumen, idioma y bateria (de izquierda a derecha): se arrastran para acomodarlos */
#define NSTAT 8

/* bar/windows.c */
extern struct wl_list wins;
extern bool on_battery; /* lo pone bar_refresh_battery */
extern bool desk_restore;
extern uint64_t desk_restore_ms, marks_dead_ms, none_ms, from_desk_ms;
extern Win *from_desk;
extern Win *last_min, *last_lost; /* la ultima ventana que se minimizo estando activa: Win+Flecha arriba la trae de vuelta */
void win_activate(Win *w);
void launch_desktop(const char *app_id);
void task_menu(Surf *bar, Win *w, int x, int width);
void restore_hidden(Win *front);
extern const struct zwlr_foreign_toplevel_manager_v1_listener FTM_EV;

/* bar/input.c */
extern struct TaskDragState task_drag;
extern struct StatusDragState status_drag; /* last: con el que se acaba de cambiar (evita que tiemble) */
extern struct PinDragState pin_drag;
extern int nwins;
extern struct RefocusState refocus;
extern struct DndSpringState dnd_spring;
extern Win *dnd_spring_last; /* la ultima que se abrio: volver a otra (incluida la de origen) si funciona */
void refocus_stop(void);
void refocus_set(Win *w);
void dnd_spring_stop(void);
void bar_motion(Surf *f, int x, int y);
void bar_leave(Surf *f);
void bar_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
void bar_release(Surf *f, int x, int y, uint32_t button);
void bar_scroll(Surf *f, int x, int y, int dir);
void bar_closed(Surf *f);

/* bar/pins.c */
extern TPin *pins;
extern int npins;
void pins_load(void);
void pins_save(void);
int pin_of(const char *id);
int task_slots(Slot *out, int max);
int pin_move(int p, int to);
void pin_launch(int p);
void pin_menu(Surf *bar, int p, int x, int width);

/* bar/menu.c */
extern struct MenuState menu_st;
void set_layer(void);

/* bar/groups.c */
extern struct GroupHoverState group_hover; /* miniaturas de un grupo al pasar el raton */
bool win_same_app(Win *a, Win *b);
int group_count(Win *w);
Win *group_active(Win *w);
void group_hover_open(void);
void group_hover_cancel(void);
void group_hover_over(Surf *bar, Win *lead, int x, int wd);

/* bar/start_menu.c */
void start_context_action(int id, void *u);
void start_context_menu(Surf *bar, int x, int w);
void bar_context_menu(Surf *bar, int x);

/* bar/status.c */
extern char bt_icon[2][2][48];
void status_menu(Surf *bar, int kind, int idx, int x, int w);

/* bar/battery.c */
extern char bat_text[32], bat_icon[2][48], bat_pct_text[8];
extern bool bat_low, have_bat;
char *first_line(const char *path);

/* bar/network.c */
extern char net_text[32], net_icon[2][48];

/* bar/volume.c */
extern char vol_text[32], vol_icon[2][48];
void volume_step(int dir);

/* bar/brightness.c */
extern char *led_paths[8];
extern int nleds;
int brightness_step(int dir);

/* bar/layouts.c */
extern char layout_text[8];
extern char *layouts[4];
extern int nlayouts;
void refresh_layout(void);
void layouts_load(void);
extern bool layout_told; /* Win+Espacio avisa por el fifo ("labwc-msg layout"): no hace falta mirar cada segundo */
void bt_watch(void);
void layout_menu(Surf *bar, int x, int w);

/* bar/bar.c */
extern char clock_text[64];
int bar_button_pane(int kind); /* K_NET -> PANE_NET...; 0 = no abre panel */

/* bar/bluetooth.c */
extern int bt_on; /* -1: sin adaptador / sin BlueZ */
void bt_restore(void);
int bt_changed(sd_bus_message *m, void *u, sd_bus_error *e);
void bt_query(void);
int bt_owner(sd_bus_message *m, void *u, sd_bus_error *e);

/* bar/session_state.c */
extern bool session_ready; /* ya se restauro lo de la sesion anterior: desde aqui se guardan los cambios */
bool session_get(const char *k, char *out, size_t n);
void session_put(const char *k, const char *v);
int wifi_changed(sd_bus_message *m, void *u, sd_bus_error *e);
int session_restore(sd_event_source *src, uint64_t t, void *u);

/* bar/meters.c */
extern int meter_v[NM]; /* 0..100 */
extern char meter_tip[NM][64], meter_val[NM][16]; /* meter_val: el numero que se ve (temperatura, GHz) */ /* el valor exacto, para el globo al pasar el raton */

/* bar/paint.c */
void anim_on(void);
void bar_paint(Surf *f, Ctx *c);

/* bar/tooltip.c */
extern struct TooltipState tooltip;
void tooltip_hide(void);
void tooltip_update(void);
void tooltip_hover(Surf *bar, int i, int cx);

/* bar/order.c */
extern int status_order[NSTAT]; /* como Windows 10; los medidores a la izquierda */
bool is_meter(int k);
bool is_stat(int k);
bool status_drag_gap(int kind);
void status_order_load(void);
void status_order_save(void);
void status_order_move(int kind, int to);
