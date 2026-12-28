#pragma once
#include "shell.h"

/* K_SYS: RAM, CPU y red juntas; K_BOXED: icono de la cajita ^, para su globo */
enum { K_NONE, K_START, K_TASK, K_PIN, K_TRAY, K_DRIVES, K_NET, K_BT, K_VOL, K_LAYOUT, K_BAT, K_CLOCK, K_POWER, K_NOTIF, K_DESK, K_TRAYBOX,
    K_SYS, K_TEMP, K_FREQ, K_BOXED, K_NKIND };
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
#define MI(l, id) (MItem){strdup(l), id, true}
#define MSEP (MItem){strdup(""), 0, false, true}
#define NMS "org.freedesktop.NetworkManager"
enum { M_RAM, M_CPU, M_NET, M_TEMP, M_FREQ, NM }; /* los medidores: su lugar en S.meter y meter_v */
/* orden de Wi-Fi, Bluetooth, volumen, idioma y bateria (de izquierda a derecha): se arrastran para acomodarlos */
#define NSTAT 8

/* estado de los iconos de la derecha: lo pone cada modulo y lo leen el dibujo, los globos y los menus. */
extern struct NetState { enum { NET_OFF, NET_WIRED, NET_WIFI } kind; int pct; char icon[48]; } net; /* pct: senal, -1 si no se sabe */
extern struct VolState { int pct; bool muted; char icon[48]; } vol; /* pct -1: sin sonido */

/* bar/windows.c */
extern struct wl_list wins;
bool win_alive(const Win *w);
void win_activate(Win *w);
void launch_desktop(const char *app_id);
void task_menu(Surf *bar, Win *w, int x, int width);
extern const struct zwlr_foreign_toplevel_manager_v1_listener FTM_EV;

/* bar/input.c */
extern struct TaskDragState task_drag;
extern struct StatusDragState status_drag; /* last: con el que se acaba de cambiar (evita que tiemble) */
extern struct PinDragState pin_drag;
extern struct RefocusState refocus;
extern struct DndSpringState dnd_spring;
extern Win *dnd_spring_last; /* la ultima que se abrio: volver a otra (incluida la de origen) si funciona */
void refocus_stop(void);
void refocus_set(Win *w);
void bar_motion(Surf *f, int x, int y);
void bar_leave(Surf *f);
void bar_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
void bar_release(Surf *f, int x, int y, uint32_t button);
void bar_scroll(Surf *f, int x, int y, int dir);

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
void menu_forget(void *data);

/* bar/preview.c */
void preview_open(Surf *bar, int ax, int aw, const PvItem *items, int n);
void preview_close(void);
bool preview_is_open(void);

/* bar/groups.c */
extern struct GroupHoverState group_hover; /* miniaturas de un grupo al pasar el raton */
bool win_same_app(Win *a, Win *b);
int group_count(Win *w);
Win *group_active(Win *w);
void group_hover_open(void);
void group_hover_in(bool in);
void group_hover_cancel(void);
void group_hover_over(Surf *bar, Win *lead, int x, int wd);

/* bar/context_menus.c */
void start_context_menu(Surf *bar, int x, int w);
void power_menu(Surf *bar, int x, int w);
void status_menu(Surf *bar, int kind, int idx, int x, int w);

/* bar/status.c */
bool bar_stat_shown(int kind);
int bar_hidden_n(void);
int bar_hidden_kind(int j);
pixman_image_t *bar_stat_img(int kind, int px);
void bar_stat_set(int kind, bool show);
void bar_stat_open(int kind, Surf *bar, int ax, int aw, uint32_t button);
void drag_icon(Surf *from, pixman_image_t *img); /* icono que sigue al raton al arrastrar (NULL: quitarlo) */

/* bar/tray.c */
typedef struct TrayItem TrayItem;               /* el icono de una app; bar: los de la barra, si no los de la cajita ^ */
TrayItem *tray_at(int idx, bool bar);
bool tray_on_bar(TrayItem *it);
const char *tray_tip(int idx, bool bar);
pixman_image_t *tray_img(TrayItem *it, int px);
int tray_count(bool bar);
int tray_width(void);
void tray_paint(Ctx *c, int x, int h, int mark);
void tray_click(TrayItem *it, Surf *from, int x, int w, uint32_t button);
void tray_scroll(int idx, int dir);
void tray_move(TrayItem *it, bool bar, int pos);

/* bar/tray_box.c */
bool tray_box_arrow(void);                      /* hay que mostrar la flechita ^ */
void tray_box(Surf *bar, int x, int w);         /* abre o cierra la cajita */
void tray_box_place(const BarData *b, int cx);  /* cx: el centro de la flechita */
bool tray_box_owns(const Surf *f);
void tray_box_gone(const TrayItem *it);
void tray_drag_begin(Surf *f, Surf *bar, TrayItem *it, int vk); /* f: donde se apreto; vk: icono de sistema, si no es de una app */
void tray_drag_over(int x, int y);
bool tray_drag_end(void);
int tray_drag_mark(const BarData *b);

/* bar/network.c */
void bar_refresh_net(void);
void net_tip(char *out, size_t n);

/* bar/volume.c */
void volume_step(int dir);
void volume_mute(void);

/* bar/brightness.c */
int brightness_step(int dir);

/* bar/layouts.c */
extern char layout_text[8];
extern int nlayouts;
extern bool layout_told; /* Win+Espacio avisa por el fifo ("labwc-msg layout"): no hace falta mirar cada segundo */
void layouts_init(void);
int layout_restore(sd_event_source *src, uint64_t t, void *u);
void refresh_layout(void);
void layout_menu(Surf *bar);

/* bar/bar.c */
extern char clock_text[64];
int bar_button_pane(int kind); /* K_NET -> PANE_NET...; 0 = no abre panel */

/* bar/meters.c */
extern int meter_v[NM];                              /* 0..100 */
extern char meter_tip[NM][64], meter_val[NM][16];    /* el valor exacto (globo) y el numero que se ve (temperatura, GHz) */

/* bar/paint.c */
void anim_on(void);
void bar_paint(Surf *f, Ctx *c);

/* bar/tooltip.c */
void tooltip_hide(void);
void tooltip_update(void);
void tooltip_hover(Surf *bar, int kind, int idx, int x, int up);
void tooltip_output_gone(Output *o);

/* bar/order.c */
extern int status_order[NSTAT]; /* como Windows 10; los medidores a la izquierda */
bool is_meter(int k);
bool is_stat(int k);
void status_order_load(void);
void status_order_save(void);
void status_order_move(int kind, int to);
