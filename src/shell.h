/* labwc-shell: barra, lista de ventanas, bandeja, notificaciones, fondo, automontaje,
 * bloqueo por inactividad y portapapeles en un solo proceso sin GTK.
 * Dibuja con pixman + fcft (lo mismo que foot y fuzzel) y usa sd-bus/sd-event de systemd. */
#pragma once
#define _GNU_SOURCE
/* las cabeceras comunes van todas aqui: un .c solo incluye la de su modulo (y lo raro que solo use el) */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h> /* BTN_LEFT, BTN_RIGHT, BTN_MIDDLE */
#include <malloc.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <pixman.h>
#include <fcft/fcft.h>
#include <wayland-client.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include "wlr-layer-shell.h"
#include "xdg-shell.h"
#include "wlr-foreign-toplevel.h"
#include "viewporter.h"
#include "ext-idle-notify.h"
#include "ext-data-control.h"
#include "ext-toplevel-list.h"
#include "cursor-shape.h"

/* medidas de Windows 10 al 100 % */
#define BAR_H (S.bar_small ? 30 : 40)
#define WIN_TITLE 30 /* barra de titulo de las ventanas (apply.d/windows.sh) */
#define TEXT_PX 12
#define MENU_W 320 /* Inicio: riel y lista de apps */
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, a, b) MIN(MAX(v, a), b)

/* La unica paleta (ARGB), Windows 10 en modo oscuro: aqui no hay grises sueltos en cada archivo.
 * La repiten a mano settings/theme.c (CSS) y themes/Win/openbox-3/themerc y apply.d/windows.sh (labwc): cambiarlas juntas */
/* medidos en un Windows 10 21H2 de verdad, en oscuro y sin transparencias */
#define C_BAR 0xff101010     /* la barra */
#define C_BAR_HOT 0xff272727 /* raton encima, sobre la barra */
#define C_BG 0xff1f1f1f      /* Inicio, paneles y avisos */
#define C_HOVER 0xff353535   /* renglon con el raton encima */
#define C_BTN 0xff333333     /* botones, tarjetas, mosaicos y lo que esta activo o elegido */
#define C_BTN_HOT 0xff474747 /* lo mismo con el raton encima */
#define C_BAR_OPEN 0xff1c1c1c /* boton de la barra con su panel abierto */
#define C_BORDER 0xff4c4c4c  /* marcos y separadores */
#define C_LINE 0xff9a9a9a    /* contorno de controles, pistas de deslizadores, barra de desplazamiento */
#define C_MENU 0xff2b2b2b    /* menus de clic derecho y miniaturas */
#define C_MENU_HOT 0xff414141
#define C_MENU_SEP 0xff808080
#define C_MENU_EDGE 0xffa0a0a0
#define C_INK 0xff000000     /* tinta sobre blanco */
#define C_FG 0xffffffff
#define C_DIM 0xffa6a6a6     /* texto secundario */
#define C_OFF 0xff7a7a7a     /* texto de lo que no se puede usar */
#define C_ACCENT S.accent
#define C_ACCENT_HI S.accent_hi
#define C_ACCENT_LINE S.accent_line /* raya bajo las ventanas de la barra */
#define C_LINK S.link        /* enlaces y texto de color */
#define C_RED 0xffe81123

/* ~/.config/labwc/settings.ini (lo escribe labwc-settings). Los campos estan en core/settings.def */
struct Settings {
  uint32_t accent, accent_hi, accent_line, link; /* el acento, mas claro para el raton encima, para rayas y para texto */
  bool meter[5];          /* barritas de RAM, CPU, red, temperatura y GHz junto al Wi-Fi (apagadas de fabrica) */
  char meter_text[5][32]; /* su texto al lado (temperatura y GHz muestran su valor) */
#define BOOL(f, sec, key, def, fx) bool f;
#define IS(f, sec, key, val, fx) bool f;
#define NUM(f, sec, key, def, lo, hi, fx) int f;
#define TEXT(f, n, sec, key, def, fx) char f[n];
#include "core/settings.def"
#undef BOOL
#undef IS
#undef NUM
#undef TEXT
};
extern struct Settings S;
void settings_load(void);
void night_apply(void);                          /* luz nocturna segun S.night (system/night_light.c) */
void settings_set(const char *section, const char *key, const char *val);

typedef struct Output Output;
void night_output_gone(Output *o);
typedef struct Surf Surf;
struct ext_session_lock_v1;
struct ext_session_lock_surface_v1;

typedef struct Buf {
  struct wl_buffer *b;
  void *data;
  size_t size;
  int w, h, stride;
  bool busy;
  pixman_image_t *img;
} Buf;

/* pintar recibe coordenadas logicas; las funciones de dibujo multiplican por la escala */
typedef struct Ctx {
  pixman_image_t *img;
  int s;
  pixman_box32_t clip; /* en pixeles: fuera de aqui no se dibuja (vacio: sin limite) */
} Ctx;

struct Surf {
  struct wl_list link;
  struct wl_surface *s;
  struct zwlr_layer_surface_v1 *ls;
  struct xdg_surface *xs;
  struct xdg_popup *xp;
  struct ext_session_lock_surface_v1 *lks; /* pantalla de bloqueo (screen/lock.c) */
  int w, h, scale;
  bool configured, dirty;
  bool opaque;                  /* su paint la cubre entera con colores solidos: no se limpia antes, y labwc no mezcla lo de abajo */
  bool flyout;                  /* tiene el teclado mientras esta abierta: al perderlo se cierra (Inicio, paneles) */
  bool rgb565;                  /* opaca y grande (pantalla de bloqueo): buffers de 16 bits, la mitad de memoria */
  Buf buf[2];
  Output *out;
  void *data;
  void (*paint)(Surf *, Ctx *);
  void (*press)(Surf *, int x, int y, uint32_t button, uint32_t serial);
  void (*release)(Surf *, int x, int y, uint32_t button);
  void (*motion)(Surf *, int x, int y);
  void (*leave)(Surf *);
  void (*scroll)(Surf *, int x, int y, int dir);
  void (*scroll_px)(Surf *, int x, int y, int px); /* desplazamiento fino, en pixeles: listas. scroll va por pasos: valores */
  void (*closed)(Surf *); /* el compositor la cerro (popup_done) */
  void (*on_configure)(Surf *); /* superficies que se dibujan por su cuenta (fondo) */
  void (*on_resize)(Surf *);    /* aviso al saber el tamano; se sigue pintando con paint */
  int cursor;                   /* forma del puntero (0 = normal) */
  uint32_t *tiles;              /* huella de cada cuadro de 64 px del ultimo dibujo: solo se manda lo que cambio */
  int ntx, nty;
  bool force;                   /* el compositor pidio un dibujo (configure): mandarlo entero */
  int dmg[2][4];                /* por buffer: lo que cambio desde que se dibujo (x0 y0 x1 y1, logico); vacio = todo */
  bool dfull[2];                /* por buffer: redibujar entero */
};

struct Output {
  struct wl_list link;
  struct wl_output *wl;
  uint32_t name;
  int scale, transform; /* transform: WL_OUTPUT_TRANSFORM_*, pantalla girada */
  char conn[32]; /* nombre del conector: eDP-1, HDMI-A-1... */
  bool applied;
  Surf bar, wall;
  bool bar_up;
  void *gamma; /* luz nocturna: zwlr_gamma_control_v1 mientras esta prendida */
};

struct G {
  uint32_t gamma_name, vkbd_name, vptr_name, lock_name;
  int synth; uint64_t synth_ms; /* clics que mandamos nosotros (ver unfocus_windows) */
  struct wl_display *dpy;
  struct wl_registry *reg;
  struct wl_compositor *comp;
  struct wl_shm *shm;
  bool rgb565; /* el compositor acepta buffers de 16 bits (fondo a la mitad de memoria) */
  struct zwlr_layer_shell_v1 *layer;
  struct xdg_wm_base *wm;
  struct wp_viewporter *vp;
  struct zwlr_foreign_toplevel_manager_v1 *ftm;
  bool popup_nograb; /* el siguiente popup sin agarre: las miniaturas salen al pasar el raton, no con clic */
  uint32_t extl_name, opm_name, tcap_name, ccap_name, scopy_name; /* se piden solo al usarse: recortador, miniaturas de la barra */
  struct wl_seat *seat;
  struct wl_data_device_manager *ddm;
  struct wl_data_device *ddev;
  struct wl_pointer *pointer;
  struct wp_cursor_shape_manager_v1 *cursor;
  struct wp_cursor_shape_device_v1 *cursor_dev;
  struct ext_idle_notifier_v1 *idle;
  struct ext_data_control_manager_v1 *dctl;
  struct wl_list outputs; /* Output */
  struct wl_list surfs;   /* Surf con contenido */
  sd_event *ev;
  sd_bus *user, *sys;
  char *rt, *cfg, *home;
  Surf *focus; /* superficie bajo el puntero */
  int px, py;
  uint32_t serial;
};
extern struct G G;

/* Llamadas a D-Bus que esperan respuesta: 2 s como mucho (de fabrica son 25). Un reproductor o servicio trabado no congela
 * la barra. Las asincronas siguen con su limite normal: conectar Bluetooth o pedir una contrasena puede tardar. */
#define BUS_WAIT(bus, call) ({ sd_bus *b_ = (bus); sd_bus_set_method_call_timeout(b_, 2000000); int r_ = (call); sd_bus_set_method_call_timeout(b_, 0); r_; })
#define sd_bus_call_method(bus, ...) BUS_WAIT(bus, (sd_bus_call_method)(b_, __VA_ARGS__))
#define sd_bus_get_property_string(bus, ...) BUS_WAIT(bus, (sd_bus_get_property_string)(b_, __VA_ARGS__))
#define sd_bus_get_property_trivial(bus, ...) BUS_WAIT(bus, (sd_bus_get_property_trivial)(b_, __VA_ARGS__))
/* cambiar una propiedad no espera: quien necesite saber que termino pasa done (o NULL) */
#pragma GCC poison sd_bus_set_property
#define bus_set(dest, path, iface, prop, done, type, value) \
  sd_bus_call_method_async(G.sys, NULL, dest, path, "org.freedesktop.DBus.Properties", "Set", done, NULL, "ssv", iface, prop, type, value)
/* BlueZ, sin esperar: metodo o propiedad (si o no) de "Device1" o "Adapter1" */
#define bluez(path, iface, method, done, u, ...) \
  sd_bus_call_method_async(G.sys, NULL, "org.bluez", path, "org.bluez." iface, method, done, u, __VA_ARGS__)
#define bluez_set(path, iface, prop, on, done) bus_set("org.bluez", path, "org.bluez." iface, prop, done, "b", (int)(on))
#define sd_bus_list_names(bus, ...) BUS_WAIT(bus, (sd_bus_list_names)(b_, __VA_ARGS__))

/* ---------- tipos que usan varias funciones de abajo ---------- */
typedef struct { const uint32_t *px; int w, h; bool bgr; } Grab; /* imagen de una ventana o pantalla, sin huecos entre filas; bgr: rojo y azul al reves */
typedef struct { struct ext_foreign_toplevel_handle_v1 *h; char *title, *app_id; bool used; int slot; } Toplevel; /* used: para quien la pidio */
typedef struct { /* list: NULL si no hay nada en marcha */
  struct ext_foreign_toplevel_list_v1 *list;
  struct ext_foreign_toplevel_image_capture_source_manager_v1 *sources;
  struct ext_image_copy_capture_manager_v1 *copier;
  struct wl_callback *sync;
  struct Shoot *now;
  void (*ready)(void), (*got)(int slot, const Grab *g);
  Toplevel **v;
  int n;
} Toplevels;
typedef void (*CaptureFn)(const char *out, int status, void *data);
typedef void (*BinaryFn)(const void *buf, size_t size, void *data);
typedef enum { F_NORMAL, F_BOLD, F_MID, F_MID_BOLD, F_BIG, F_BIG_BOLD, F_NKIND } FontKind; /* BOLD: seminegrita. MID (busqueda) y BIG (avisos): uno y dos puntos mas. Se cargan al usarlas */
typedef struct { char *name, *generic, *exec, *icon, *keywords, *only, *not, *url; bool app, link, nodisplay, hidden, term; } DEntry;
typedef struct MItem {
  char *label;
  int id;
  bool enabled, sep, toggle, checked, header;
  int indent;
  const char *icon; /* opcional: icono a la izquierda (no se libera) */
  bool submenu; /* abre a un lado los que le siguen con mas sangria (como "New ›" en Windows) */
} MItem;
typedef void (*MenuFn)(int id, void *data);
typedef struct { void *key; const char *title, *app_id, *icon; } PvItem;
enum { PANE_BAT = 1, PANE_NET, PANE_BT, PANE_VOL, PANE_NOTIF, PANE_CAL, PANE_PROJ, PANE_LANG };
enum { L_APPS = 1, L_SHUTDOWN, L_CLIP }; /* que muestra el lanzador */
typedef struct { const char *label, *icon, *act; } PowerItem;
enum { P_LOCK, P_SLEEP, P_HIBERNATE, P_SIGN_OUT, P_RESTART, P_SHUT_DOWN, P_N }; /* indices de POWER */
typedef struct { uint32_t id; const char *app, *summary, *body, *icon, *entry; time_t when; } NoteView;
/* sink: recibe audio; audio: ya lo tiene conectado; headset: auricular o manos libres */
typedef struct { char path[128], name[96], icon[48]; bool paired, connected, sink, headset, audio; int battery; } BtDev;
struct Bt { int on, n; char adapter[128]; BtDev *dev; }; /* on -1: sin adaptador o sin BlueZ */
enum { BT_PAIR = 1, BT_CONNECT, BT_DISCONNECT, BT_FORGET };
enum { U_MOVE = 1, U_COPY, U_TRASH };
typedef struct UndoOp UndoOp;
#define TERM_SH "\"${XDG_CONFIG_HOME:-$HOME/.config}/labwc/terminal\" -e "
enum { DO_UNFOCUS = 1, DO_MAXIMIZE, DO_ONTOP, DO_CLOSE, DO_KEYS }; /* XF86Launch9 a 5 en rc.xml; maximizar: el siguiente paso de Win+Arriba */

/* ---------- funciones publicas, por archivo ---------- */

/* bar/bar.c */
void bar_destroy(Output *o);
void bar_tick(void);
bool bar_needs_seconds(void);
void bars_rebuild(void);
void bars_sync(void);
void tasks_init(void);
void bar_task_key(int k);
void bar_pane_key(const char *name);
void bar_start_menu_key(void); /* Win+X */
void bar_set_layer(void);

/* bar/battery.c */
extern struct BatState { bool have, plugged, saver; int pct; char icon[48]; } bat;
bool on_battery(void); /* laptop desenchufada */
int battery_minutes(bool charging);
void bar_refresh_battery(void);
bool battery_saver(void); /* esta activo */
void battery_saver_set(bool on); /* a mano, hasta enchufarla */


/* bar/input.c */
void bar_dnd_motion(Surf *bar, int x); /* arrastre de archivos sobre la barra */
void bar_dnd_end(void);

/* bar/layouts.c */
void bar_layout_changed(void);
const char *layout_code(int i);
void layout_pick(int i);
const char *bar_layout_name(void); /* "US", "LATAM"... (vacio con un solo idioma) */

/* bar/menu.c */
void menu_show(Surf *bar, int ax, int aw, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *));
void menu_close(void);
void menu_show_at(Surf *parent, int x, int y, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *));
bool menu_is_open(void);
void menu_key(uint32_t sym); /* flechas, Enter y Esc en los menus emergentes */

/* bar/meters.c */
bool bar_meters_running(void);
void bar_meters_changed(void);

/* bar/pins.c */
bool taskbar_pinned(const char *desktop_id); /* "firefox.desktop" */
void taskbar_pin(const char *desktop_id, bool on);

/* bar/preview.c */
void preview_reset(void);

/* bar/context_menus.c */
void open_settings(const char *page); /* NULL: la que estaba */

/* bar/tray_box.c */
bool tray_box_open(void);
void tray_box_close(void);

/* bar/tray.c */
void tray_init(void);

/* bar/volume.c */
void bar_set_volume(int pct, bool muted);
void bar_refresh_volume(void);
void bar_osd(const char *what);                                     /* teclas de volumen, microfono y brillo */

/* bar/windows.c */
void win_up_key(void);
void win_alttab_key(void);
void win_close_key(void);
void show_desktop(void);
void win_minimize_all(void);
void win_restore_all(void);
void win_only_active(void); /* minimiza las demas, o las devuelve */
bool bar_win_active(void);
const char *last_app(void); /* app_id de la ultima ventana activa ("" si ninguna) */

/* core/capture.c */
/* cuando llega la lista, ready() pone slot >= 0 a las ventanas que quiere; got() recibe cada imagen (vale solo ahi)
 * y al final -1 y NULL. false: labwc viejo, no se puede */
bool toplevels_get(Toplevels *w, void (*ready)(void), void (*got)(int slot, const Grab *g));
void toplevels_free(Toplevels *w); /* tambien cancela */
/* margen de la sombra en la captura de una ventana que dibuja su propio marco (GTK). false: no trae */
bool grab_shadow(const Grab *g, int *side, int *top, int *bottom);
uint32_t *grab_copy(const Grab *g, int transform, int *w, int *h); /* derecha, sin bgr y con alfa ff. Soltar con free */
/* una pantalla con el puntero. got recibe la imagen (es suya: free) o NULL si fallo. Soltar con screen_free, que tambien cancela */
struct ScreenShoot *screen_shoot(const Output *o, void (*got)(void *u, uint32_t *px, int w, int h), void *u);
void screen_free(struct ScreenShoot *c);

/* core/bus.c */
bool bus_next(sd_bus_message *m, const char *pair, const char **k); /* recorrer un diccionario */
char *bus_str(sd_bus_message *m);
void bus_copy(sd_bus_message *m, char *out, size_t n);
int bus_int(sd_bus_message *m, const char *sig, int def);

/* core/commands.c */
void shell_command(const char *what); /* lo mismo que "labwc-msg ..." */
bool popups_close(void);               /* cierra recortador, panel, Inicio y menus; true si habia algo abierto */

/* core/keyboard.c */
void kb_acquire(void);
void kb_release(void);
bool kb_ctrl(void);
bool kb_shift(void);
bool text_key(char *s, size_t cap, uint32_t sym, const char *utf8);

/* core/loop.c */
void tick_now(void);
void surfs_render(void); /* dibujar ya, sin esperar al final de la vuelta */

/* core/pointer.c */
void surf_cursor(Surf *f, int shape); /* forma del puntero (0 = normal) */
void pointer_surface(struct wl_surface *s, int hx, int hy); /* imagen propia del puntero (NULL: la normal) */

/* core/process.c */
pid_t spawn(const char *const argv[], int in_fd);
pid_t spawn_sh(const char *cmd);
void spawn_out(const char *const argv[], int out_fd);
void wait_child(pid_t pid, void (*fn)(int status, void *data), void *data);
void capture_binary(const char *const argv[], BinaryFn fn, void *data);
void capture(const char *const argv[], CaptureFn fn, void *data);
char *run_out(const char *const argv[], size_t *len);

/* core/surface.c */
void surf_init(Surf *f);
void surf_plain(Surf *f, int w, int h); /* superficie sin papel (icono que sigue al raton al arrastrar) */
void surf_layer(Surf *f, Output *o, uint32_t layer, uint32_t anchor, int w, int h, int zone, const char *ns);
void surf_popup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h, bool up);
void surf_flyout(Surf *f, Surf *bar, int x, int w, int h); /* ventana pegada a la barra: paneles y cajita ^ */
void surf_focus_lost(struct wl_surface *s);
void surf_popup_resize(Surf *f, int ax, int ay, int aw, int ah, int w, int h, bool up);
void surf_subpopup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h);
void surf_resize(Surf *f, int w, int h);
void surf_input(Surf *f, bool on); /* false: los clics la atraviesan. Vale desde el siguiente commit */
void surf_destroy(Surf *f);
bool surf_alive(const Surf *f); /* sigue abierta: para lo que contesta mas tarde */
void surf_dirty(Surf *f);
void surf_dirty_rect(Surf *f, int x, int y, int w, int h); /* solo ese pedazo cambio: se redibuja y se manda solo eso */
void bar_dirty_all(void);
void surf_lock(Surf *f, Output *o, struct ext_session_lock_v1 *lk);
struct wl_buffer *shm_buffer(int w, int h, int stride, uint32_t fmt, void **data); /* data: para dibujar; al acabar, munmap de stride * h */

/* core/util.c */
char xml_entity(const char **s);
char *read_file(const char *path, size_t *len);
char *read_in(const char *dir, const char *name);
char *line_of(const char *dir, const char *name); /* solo la primera linea */
FILE *save_begin(const char *path);               /* escribir aqui y terminar con save_end: nunca queda a medias */
bool save_end(FILE *f, const char *path, bool ok);
bool save_text(const char *path, const char *text);
bool save_cfg(const char *name, const char *text); /* ~/.config/labwc/NAME */
char *path_join(const char *a, const char *b);
char *data_dirs(bool home); /* carpetas de datos separadas por ":" (home: primero la del usuario) */
char *xdg_dir(const char *var, const char *def); /* carpeta XDG o la de siempre dentro de HOME */
char *cache_file(const char *name);               /* ~/.cache/labwc-shell/NAME; crea la carpeta */
uint64_t now_ms(void); /* reloj monotonico */
sd_event_source *timer_after(uint64_t ms, sd_event_time_handler_t fn, void *data);
extern char *term_path; /* ~/.config/labwc/terminal: la terminal elegida en Settings > Default apps */
void fd_send(int fd, const char *s);

/* desk/desk.c */
void desk_init(void);
void desk_screen(void);
void desk_reload(void);
void desk_redraw(void);
void desk_output_gone(Output *o);
void desk_command(const char *what);

/* desk/dnd.c */
void desk_drop_place(const char *dir, const char *name); /* llego un archivo arrastrado: su casilla es donde se solto */
bool desk_dnd_enter(Surf *f, int x, int y, struct wl_data_offer *o, uint32_t serial, bool uris);
void desk_dnd_motion(int x, int y);
bool desk_dnd_drop(struct wl_data_offer *o, bool move); /* true: se queda con la oferta y la suelta al acabar */
void desk_dnd_leave(void);

/* desk/keys.c */
void desk_kfocus(struct wl_surface *s, bool in);
bool desk_wants_kb(void);
bool desk_key(uint32_t sym, const char *utf8);

/* desk/open.c */
int desk_cell(const char *path);              /* casilla de un archivo del Escritorio, -1 si no es de ahi */

/* desk/positions.c */
void desk_cell_set(const char *path, int cell); /* cuando vuelva a aparecer, que sea en esa */

/* desk/undo.c */
UndoOp *undo_new(int kind);
void undo_pair(UndoOp *u, const char *a, const char *b); /* U_COPY: a = "" archivo nuevo, "/" carpeta nueva */
void undo_do(UndoOp *u);                                 /* mueve o copia a -> b y lo guarda */
void undo_done(UndoOp *u);                               /* ya esta hecho: lo guarda */
void undo_step(bool redo);
void undo_drag_begin(char *const *paths, int n);
void undo_drag_end(bool dropped);
void undo_fm(const char *what);

/* draw/big_text.c */
int text_px(Ctx *c, int px, bool light, int x, int y, int h, uint32_t argb, const char *s);
int text_px_width(Ctx *c, int px, const char *s);
void text_px_reset(void);

/* draw/desktop_entry.c */
char *desktop_lookup(const char *app_id, const char *key);
bool dentry_read(const char *path, DEntry *e); /* .desktop -> campos (nombre traducido) */
void dentry_free(DEntry *e);
char *exec_line(const char *exec, bool term);      /* Exec= lista para sh (term: dentro de la terminal) */
char *exec_file_line(const char *exec, bool term); /* igual, con los archivos en "$1" o "$@" */
int dentry_actions(const char *path, char **names, char **execs, int max);

/* draw/icon_theme.c */
void draw_icon(Ctx *c, const char *name, int x, int y, int px);
pixman_image_t *app_icon_get(const char *name, int px);              /* icono de app, o el generico si no lo hay */
void app_icon(Ctx *c, const char *name, int x, int y, int px);
void icons_reset(void);
pixman_image_t *icon_get(const char *name, int px, const char *theme_path);

/* draw/images.c */
pixman_image_t *icon_from_rgba(uint8_t *rgba, int w, int h, int px);
pixman_image_t *icon_from_argb(int w, int h, const uint8_t *data, int px); /* bytes A R G B, como los da la bandeja */
pixman_image_t *icon_load_file(const char *path, int px);
pixman_image_t *logo_get(const char *name, int px, int maxw);
bool image_cover(const char *path, pixman_image_t *dst);
pixman_image_t *icon_from_memory(const uint8_t *buf, size_t len, int px);
pixman_image_t *image_shrink(pixman_image_t *im, int w, int h); /* reducida a w x h como mucho; suelta la original */

/* draw/rects.c */
void fill(Ctx *c, int x, int y, int w, int h, uint32_t argb);
void frame(Ctx *c, int x, int y, int w, int h, uint32_t argb);
void cross(Ctx *c, int x, int y, int n, int w, uint32_t argb); /* una X de n renglones */
void clip_set(Ctx *c, pixman_box32_t b);
bool row_seen(Ctx *c, int y, int h); /* ¿toca lo que se esta redibujando? un renglon que no, ni se mide */
pixman_box32_t clip_to(Ctx *c, int x, int y, int w, int h); /* dibujar solo ahi dentro; devuelve lo que habia, para clip_set */
void fill_round(Ctx *c, int x, int y, int w, int h, int r, uint32_t argb);
void icon_draw(Ctx *c, pixman_image_t *img, int x, int y, int size);

/* draw/text.c */
void draw_init(void);
int text_width(Ctx *c, FontKind k, const char *s);
size_t text_fit(Ctx *c, FontKind k, const char *s, int maxw); /* cuantos bytes de s caben */
int text_draw(Ctx *c, FontKind k, int x, int y, int h, int maxw, uint32_t argb, const char *s);
int font_line(Ctx *c, FontKind k);
int text_wrap(Ctx *c, FontKind k, const char *s, int maxw, char **lines, int max);

/* draw/thumbnails.c */
pixman_image_t *thumb_create(const char *path, int px); /* el llamador libera la imagen si existe */

/* launcher/clips.c */
int clip_worker(const char *kind, const char *id, int w, int h);


/* launcher/launcher.c */
void launcher_toggle(int mode, bool win_key);
bool launcher_open(void);
bool launcher_start(void); /* abierto y es el menu Inicio */
void launcher_close(void);
void launcher_key(uint32_t sym, const char *utf8);
bool launcher_owns(Surf *f);                     /* el menu sale de Win+V (no cerrarlo) */

/* notify/history.c */
int notify_history(NoteView *out, int max);
int notify_unread(void);
bool notify_has_history(void);
void notify_seen(void);
void notify_clear(void);
void notify_remove(const uint32_t *ids, int n); /* solo esos del historial */
bool notify_find(uint32_t id, NoteView *out);

/* notify/local.c */
void notify_local(const char *app, const char *icon, const char *summary, const char *body);
void notify_osd(const char *icon, const char *summary, int value); /* indicador de volumen/brillo */
void notify_urgent(const char *icon, const char *summary, const char *body);

/* notify/notify.c */
void notify_init(void);
void notify_settings_changed(void);

/* notify/popups.c */
void notify_screens_changed(void);

/* pane/battery.c */
void pane_power_changed(void);

/* pane/calendar.c */
void pane_tick(void); /* el reloj cambio de minuto */

/* pane/input.c */
void pane_key(uint32_t sym, const char *utf8);

/* pane/language.c */
void layout_info(int i, const char **abbr, const char **name, const char **keyboard); /* "ENG", "English (United States)", "US" */

/* pane/notifications.c */
bool notif_dnd(void);
void pane_notes_changed(void); /* llego un aviso: si el panel esta abierto, que salga */
void notif_dnd_toggle(void);

/* pane/pane.c */
int pane_kind(void);                  /* panel abierto (0 = ninguno) */
void pane_toggle(int kind, Surf *bar);
void pane_close(void);
bool pane_open(void);

/* pane/bluetooth.c */
void bt_pane_changed(void);
bool bt_pane_say(const char *text);

/* pane/sound.c */
void bt_audio_use(const char *addr, CaptureFn done, void *data); /* sacar el sonido por ahi */

/* screen/lock.c */
void lock_now(void);
bool lock_active(void);
void lock_sleep(void);   /* va a dormir: bloquear, o volver al reloj */
void lock_resumed(void); /* desperto: ya se puede escribir */
void lock_init(void);               /* si se reinicio estando bloqueado, vuelve a bloquear */
void lock_key(uint32_t sym, const char *utf8);
void lock_tick(void);
void lock_trim(void); /* 3 s sin dibujar: soltar el fondo */
void lock_dirty(void);
void lock_power_menu(void);          /* el boton de encendido estando bloqueado */
void lock_output_gone(Output *o);

/* screen/snip.c */
void snip_start(void);
void snip_close(void);
bool snip_open(void);
void snip_key(uint32_t sym);

/* system/bluetooth.c */
extern struct Bt bt;
void bluetooth_init(void);
void bt_do(int what, const char *path); /* BT_PAIR...; cancela lo que ese aparato tuviera pendiente */
void bt_command(const char *a);
void bt_scan(bool on);                  /* 30 s como mucho */
bool bt_scanning(void);
void bt_power(bool on);                 /* y asi se queda al reiniciar */
const char *bt_doing(const char *path); /* "Pairing…" o NULL */
bool bt_pairing(const char *path);      /* lo pidio el usuario */
bool bt_known(const char *path);        /* eso, o ya emparejado */
bool bt_no_screen(const char *path);    /* audifonos: no pueden mostrar un codigo */
void bt_code(const char *path, const char *text);

/* system/bt_agent.c */
void bt_agent_init(void);
void bt_agent(void); /* registrarse en BlueZ */

/* system/clip_files.c */
void clip_files(char *const *paths, int n, bool cut);
bool clip_has_files(void);
void clip_paste_files(const char *dir);
void file_errors(const char *out, const char *what);     /* aviso con lo que fallo, si algo fallo */
void files_receive(int fd, const char *dir, struct wl_data_offer *offer, bool move);
char *file_uris(char *const *paths, int n);
bool file_properties_ok(void);
void file_properties(const char *path); /* ventana de propiedades de Thunar; NULL = Papelera */

/* system/clipboard.c */
void clip_init(void);

/* system/idle.c */
void idle_init(void);
void idle_reload(void);
void idle_lock_changed(void);

/* system/labwc_actions.c */
void unfocus_windows(void);
bool labwc_do(int action);
void paste_keys(bool shift); /* Ctrl+V en la ventana con el foco; shift: Ctrl+Mayus+V */

/* system/lid.c */
void lid_reload(void);
void lid_changed(void); /* se cerro, o cambio el cargador */

/* system/logind.c */
long backlight_get(char *dev, size_t n, long *max);
void backlight_set(const char *dev, long v);

/* system/mount.c */
void mount_init(void);
int mount_count(void);
void mount_menu(Surf *bar, int ax, int aw);

/* system/power.c */
extern const PowerItem POWER[P_N];  /* bloquear, suspender... lo que se ofrece en los menus */
void power_do(const char *act);     /* PowerItem.act */
bool can_hibernate(void);
void power_key(void);               /* lo que diga Settings > Power */

/* system/power_mode.c */
void power_mode_apply(void);
void power_mode_choose(const char *mode, const char *was);

/* system/screens.c */
void screens_init(void);
void screens_changed(void);

/* system/screens_power.c */
bool screens_off(void); /* apagadas por inactividad o para dormir */

/* system/sleep.c */
void lock_locked(void);             /* ya se ve bloqueado (suelta la espera de la suspension) */

/* system/wallpaper.c */
void wall_create(Output *o);
void wall_reload(void);
