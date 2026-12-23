/* labwc-shell: barra, lista de ventanas, bandeja, notificaciones, fondo, automontaje,
 * bloqueo por inactividad y portapapeles en un solo proceso sin GTK.
 * Dibuja con pixman + fcft (lo mismo que foot y fuzzel) y usa sd-bus/sd-event de systemd. */
#pragma once
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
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
#include "cursor-shape.h"

#define BAR_H S.bar_h
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, a, b) MIN(MAX(v, a), b)

/* colores (ARGB) iguales a los del estilo anterior */
/* colores de Windows 10 en modo oscuro */
#define C_BAR 0xff000000 /* negro como la barra de Windows 10 oscuro */
/* un solo juego de grises para todo lo que se abre: menus, paneles, globos, avisos (el del menu de Windows 10 oscuro) */
#define C_BG 0xff2b2b2b
#define C_FG 0xfff2f2f2
#define C_DIM 0xffa0a0a0
#define C_ACCENT S.accent
#define C_ACCENT_HI S.accent_hi
#define C_LINK S.link          /* enlaces y texto de color */
#define C_BTN 0xff3a3a3a       /* botones, tarjetas y mosaicos sobre C_BG */
#define C_BTN_LINE 0xff6a6a6a
#define C_HOVER 0xff414141     /* al pasar el mouse */
#define C_BAR_HOT 0xff2f2f2f   /* lo mismo, pero sobre la barra negra */
#define C_ACTIVE 0xff3a3a3a
#define C_BORDER 0xff5a5a5a    /* marcos y separadores */
#define C_RED 0xffe81123
#define C_WHITE 0xffffffff

/* ~/.config/labwc/settings.ini (lo escribe labwc-settings) */
struct Settings {
  uint32_t accent, accent_hi, link;
  int bar_h, font_px;
  bool night;
  bool bar_top, bar_all, clock24, show_date, show_bt, show_net, show_vol, show_bat, show_layout, show_power, show_desk, task_labels, task_thumbnails, task_group, bat_pct, tray_all, bar_compact; /* bar_compact: iconos de la derecha juntos (Settings > Personalization) */
  int lock_dim; /* oscurecer el fondo de la pantalla de bloqueo (%) */
  int lock_min, suspend_min, screen_min, screen_min_bat, suspend_min_bat, saver; /* con cargador / con bateria; saver: % del ahorro de bateria */
  bool dim_idle; /* oscurecer la pantalla 30 s antes de bloquear/suspender */
  int bat_low, bat_crit, hib_after; /* % y minutos; 0 = no */
  char bat_action[16];             /* suspend, hibernate, poweroff, none */
  char power_button[16]; /* boton de encendido: menu, suspend, hibernate, poweroff, lock, nothing */
  int notif_history;
  char muted[256];
  int notif_timeout; /* segundos */
  bool notif_top;
  int clip_max;
  bool clip_keep, clip_paste;
  int clip_rows;
  int menu_rows, menu_width;
  bool menu_frequent;
  char icon_theme[64];
  char start_text[64], start_icon[256]; /* boton de Inicio */
  bool meter[5];          /* barritas de RAM, CPU, red, temperatura y GHz junto al Wi-Fi (apagadas de fabrica) */
  char meter_text[5][32]; /* su texto al lado (temperatura y GHz muestran su valor) */
  bool desk_icons, desk_trash;          /* iconos del escritorio y Papelera */
};
extern struct Settings S;
void settings_load(void);
void night_apply(void);                          /* luz nocturna segun S.night (misc.c) */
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
} Ctx;

struct Surf {
  struct wl_list link;
  struct wl_surface *s;
  struct zwlr_layer_surface_v1 *ls;
  struct xdg_surface *xs;
  struct xdg_popup *xp;
  struct ext_session_lock_surface_v1 *lks; /* pantalla de bloqueo (lock.c) */
  int w, h, scale;
  bool configured, dirty, opaque;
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
  void (*scroll_px)(Surf *, int x, int y, double px); /* desplazamiento fino (lista de Inicio); si esta, se usa en vez de scroll */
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
  int scale;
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
  bool popup_nograb; /* el siguiente popup sin agarre (sale al pasar el raton, no con clic) */
  uint32_t extl_name, opm_name, tcap_name, ccap_name; /* se piden solo al usarse: recortar una ventana, miniaturas de la barra */
  bool on_bat; /* laptop desenchufada: pantalla y suspension antes */ /* ext_foreign_toplevel_list: se pide solo al recortar una ventana */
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
#define sd_bus_set_property(bus, ...) BUS_WAIT(bus, (sd_bus_set_property)(b_, __VA_ARGS__))
#define sd_bus_list_names(bus, ...) BUS_WAIT(bus, (sd_bus_list_names)(b_, __VA_ARGS__))

/* main.c */
void surf_init(Surf *f);
void surf_plain(Surf *f, int w, int h); /* superficie sin papel (icono que sigue al raton al arrastrar) */
void surf_layer(Surf *f, Output *o, uint32_t layer, uint32_t anchor, int w, int h, int zone, const char *ns);
void surf_popup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h, bool up);
bool surf_popup_resize(Surf *f, int ax, int ay, int aw, int ah, int w, int h, bool up);
void open_settings(const char *page); /* bar.c */
int pane_kind(void);                  /* panel abierto (0 = ninguno) */
void surf_subpopup(Surf *f, Surf *parent, int ax, int ay, int aw, int ah, int w, int h);
void surf_resize(Surf *f, int w, int h);
void surf_destroy(Surf *f);
void surf_dirty(Surf *f);
void surf_dirty_rect(Surf *f, int x, int y, int w, int h); /* solo ese pedazo cambio: se redibuja y se manda solo eso */
void surf_cursor(Surf *f, int shape); /* forma del puntero (0 = normal) */
void bar_dirty_all(void);
pid_t spawn(const char *const argv[], int in_fd);
pid_t spawn_sh(const char *cmd);
pid_t spawn_out(const char *const argv[], int out_fd);
void wait_child(pid_t pid, void (*fn)(int status, void *data), void *data);
typedef void (*CaptureFn)(const char *out, int status, void *data);
typedef void (*BinaryFn)(const void *buf, size_t size, void *data);
void capture_binary(const char *const argv[], BinaryFn fn, void *data);
int clip_worker(const char *kind, const char *id, int px);
void capture(const char *const argv[], CaptureFn fn, void *data);
bool proc_running(const char *comm);
char *read_file(const char *path, size_t *len);
char *path_join(const char *a, const char *b);
char *xdg_dir(const char *var, const char *def); /* carpeta XDG o la de siempre dentro de HOME */
char *cache_file(const char *name);               /* ~/.cache/labwc-shell/NAME; crea la carpeta */
void panel(const char *what);
sd_event_source *timer_after(uint64_t ms, sd_event_time_handler_t fn, void *data);

/* draw.c */
void draw_init(void);
void fill(Ctx *c, int x, int y, int w, int h, uint32_t argb);
void frame(Ctx *c, int x, int y, int w, int h, uint32_t argb);
void draw_icon(Ctx *c, const char *name, int x, int y, int px);
void fill_round(Ctx *c, int x, int y, int w, int h, int r, uint32_t argb);
typedef enum { F_NORMAL, F_BOLD } FontKind; /* la negrita se simula: una fuente menos en memoria */
void fonts_reset(void);
void fonts_shrink(void); /* fuera las de respaldo que ya no se usan */
void icons_reset(void);
int text_width(Ctx *c, FontKind k, const char *s);
int text_draw(Ctx *c, FontKind k, int x, int y, int h, int maxw, uint32_t argb, const char *s);
int font_line(Ctx *c, FontKind k);
int text_wrap(Ctx *c, FontKind k, const char *s, int maxw, char **lines, int max);
pixman_image_t *icon_get(const char *name, int px, const char *theme_path);
pixman_image_t *icon_from_argb(int w, int h, const uint8_t *data, bool big_endian_argb, int px);
pixman_image_t *icon_load_file(const char *path, int px);
pixman_image_t *thumb_create(const char *path, int px); /* el llamador libera la imagen si existe */
pixman_image_t *logo_get(const char *name, int px, int maxw);
void icon_draw(Ctx *c, pixman_image_t *img, int x, int y, int size);
bool image_cover(const char *path, pixman_image_t *dst);
char *desktop_lookup(const char *app_id, const char *key);
typedef struct { char *name, *generic, *exec, *icon, *keywords, *only, *not, *url; bool app, link, nodisplay, hidden, term; } DEntry;
bool dentry_read(const char *path, const char *lang, const char *lang2, DEntry *e); /* .desktop -> campos (nombre traducido) */
void dentry_free(DEntry *e);

/* bar.c */
void bar_create(Output *o);
void bar_destroy(Output *o);
void bar_tick(void);
bool bar_meters_running(void);
bool bar_needs_seconds(void);
void bar_layout_changed(void);
void tick_now(void);
void bar_set_volume(int pct, int muted);
void bar_refresh_volume(void);
void bar_refresh_net(void);
void bar_refresh_battery(void);
void bar_flag_changed(void);
void bars_rebuild(void);
void bars_sync(void);
void tasks_init(void);
typedef struct MItem {
  char *label;
  int id;
  bool enabled, sep, toggle, checked, header;
  int indent;
  const char *icon; /* opcional: icono a la izquierda (no se libera) */
  bool submenu; /* abre a un lado los que le siguen con mas sangria (como "New ›" en Windows) */
} MItem;
typedef void (*MenuFn)(int id, void *data);
void menu_show(Surf *bar, int ax, int aw, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *));
void menu_close(void);
/* preview.c: miniaturas de un grupo de la barra al pasar el raton */
typedef struct { void *key; const char *title, *app_id, *icon; bool min; } PvItem;
void preview_open(Surf *bar, int ax, int aw, const PvItem *items, int n, void (*pick)(void *), void (*close)(void *), void (*inout)(bool));
void preview_close(void);
void preview_reset(void);
bool preview_is_open(void);
void menu_show_at(Surf *parent, int x, int y, MItem *items, int n, MenuFn fn, void *data, void (*free_data)(void *));
void bar_set_layer(void);
void bar_dnd_motion(Surf *bar, int x, int y); /* arrastre de archivos sobre la barra */
void bar_dnd_end(void);
void bar_key(const char *what);
void bar_meters_changed(void);
bool screens_off(void); /* apagadas por inactividad */
bool taskbar_pinned(const char *desktop_id); /* "firefox.desktop" */
void taskbar_pin(const char *desktop_id, bool on);
bool menu_is_open(void);
void menu_key(uint32_t sym); /* flechas, Enter y Esc en los menus emergentes */ /* "task N" / "pane ..." */

/* pane.c: paneles dentro de la barra (sin GTK) */
enum { PANE_BAT = 1, PANE_NET, PANE_BT, PANE_VOL, PANE_NOTIF, PANE_CAL, PANE_PROJ, PANE_LANG };
const char *layout_code(int i);
void layout_pick(int i);
void layout_info(int i, const char **abbr, const char **name, const char **keyboard); /* pane.c: "ENG", "English (United States)", "US" */
void pane_tick(void); /* el reloj cambio de minuto */
void pane_key(uint32_t sym, const char *utf8);
void kb_acquire(void);
void kb_release(void);
bool kb_ctrl(void);
bool kb_shift(void);
/* emoji.c: panel de emojis (Win+.), dentro del lanzador */
void emoji_draw(Ctx *c, int px, int x, int y, int w, int h, uint32_t argb, const char *s); /* draw.c */
void emoji_font_reset(void);
void icon_stroke(Ctx *c, const char *body, int x, int y, int px, uint32_t argb);
int emoji_w(void);
int emoji_h(void);
void emoji_open(void);
void emoji_free(void);
bool emoji_has_keys(struct wl_surface *s); /* es la superficie que le guarda el teclado */
void emoji_paint(Surf *f, Ctx *c, const char *q);
void emoji_key(Surf *f, uint32_t sym, const char *utf8, char *q, size_t cap);
void emoji_motion(Surf *f, int x, int y);
void emoji_leave(Surf *f);
void emoji_release(void);
void emoji_press(Surf *f, int x, int y, char *q);
void emoji_scroll(Surf *f, int x, int y, int rows);
/* launcher.c: menu Inicio, menu de energia y Win+V (reemplaza a fuzzel) */
void shell_command(const char *what);
bool launcher_open(void);
bool launcher_start(void); /* abierto y es el menu Inicio */
void launcher_close(void);
void launcher_key(uint32_t sym, const char *utf8);
void launcher_focus_lost(struct wl_surface *s);
char *run_out(const char *const argv[]);
char *run_out_len(const char *const argv[], size_t *len);
pixman_image_t *icon_from_memory(const uint8_t *buf, size_t len, int px);
/* notify.c: historial para el panel */
typedef struct { uint32_t id; const char *app, *summary, *body, *icon, *entry; } NoteView;
int notify_history(NoteView *out, int max);
int notify_unread(void);
int notify_count(void);
void notify_seen(void);
void bt_audio_use(const char *addr, CaptureFn done);
void bt_ensure(const char *path); /* dispositivo Bluetooth: confianza + audio funcionando */ /* audifono Bluetooth como salida */
void pane_toggle(int kind, Surf *bar, int ax, int aw);
bool notif_dnd(void);
bool launcher_owns(Surf *f);                     /* el menu sale de Win+V (no cerrarlo) */
void notif_dnd_toggle(void);
void notif_clear_all(void);
int bar_hidden_n(void);                          /* iconos de sistema (red, volumen, bateria, Bluetooth) que van en la cajita */
int bar_hidden_kind(int j);
pixman_image_t *bar_stat_img(int kind, int px);
void bar_stat_set(int kind, bool show);
void bar_stat_open(int kind, Surf *bar, int ax, int aw, uint32_t button);
void drag_icon(Surf *from, pixman_image_t *img); /* icono que sigue al raton al arrastrar (NULL: quitarlo) */
void pointer_surface(struct wl_surface *s, int hx, int hy); /* main.c: imagen propia del puntero (NULL: la normal) */
pixman_image_t *tray_img(int idx, bool bar, int px);
void tray_drag_slot(int idx);                    /* hueco del que se esta arrastrando en la barra (-1: ninguno) */
void pane_close(void);
bool pane_open(void);

/* tray.c */
void tray_init(void);
int tray_count(void);
int tray_width(void);
void tray_paint(Ctx *c, int x, int h);
void tray_press(Surf *bar, int x, int idx, uint32_t button);
void tray_scroll(int idx, int dir);
int tray_hidden(void);                           /* cuantos van en la cajita (la flechita ^) */
void tray_box(Surf *bar, int x, int w);         /* abre o cierra la cajita */
bool tray_box_open(void);
bool tray_box_drop(void);                        /* se solto sobre la barra un icono arrastrado desde la cajita */
void tray_hide(int idx);                         /* el icono idx de la barra pasa a la cajita */

/* notify.c */
void notify_init(void);
void notify_local(const char *icon, const char *summary, const char *body);
void notify_osd(const char *icon, const char *summary, int value); /* indicador de volumen/brillo */
void bar_osd(const char *what);                                     /* bar.c: teclas de volumen, microfono y brillo */
void notify_settings_changed(void);
void notify_screens_changed(void);

/* mount.c */
void mount_init(void);
int mount_count(void);
void mount_menu(Surf *bar, int ax, int aw);

/* screens.c */
void screens_init(void);
void screens_changed(void);

/* snip.c: recortador de pantalla */
void snip_start(bool wait);
void snip_close(void);
bool snip_open(void);
void snip_key(uint32_t sym);

/* misc.c: energia */
void power_do(const char *what); /* suspend, hibernate, poweroff */
bool can_hibernate(void);
void notify_urgent(const char *icon, const char *summary, const char *body);

/* misc.c */
void wall_create(Output *o);
void wall_reload(void);
void idle_init(void);
void clip_init(void);
void clip_files(char *const *paths, int n, bool cut);
bool clip_has_files(void);
void clip_paste_files(const char *dir);
void files_receive(int fd, const char *dir); /* soltar archivos de otra app: se copian a dir */
char *file_uris(char *const *paths, int n);
bool file_properties_ok(void);
void file_properties(const char *path); /* ventana de propiedades de Thunar; NULL = Papelera */
void idle_reload(void);

/* lock.c: pantalla de bloqueo propia (ext-session-lock), como Windows 10 */
void lock_now(void);
bool lock_active(void);
void lock_resumed(void); /* lock.c: volver al reloj al despertar */
void lock_init(void);               /* si se reinicio estando bloqueado, vuelve a bloquear */
void lock_key(uint32_t sym, const char *utf8);
void lock_tick(void);
void lock_trim(void); /* 3 s sin dibujar: soltar el fondo */
void lock_dirty(void);
const char *bar_layout_name(void); /* bar.c: "US", "LATAM"... (vacio con un solo idioma) */
void lock_power_menu(void);          /* el boton de encendido estando bloqueado */
void power_key(void);               /* misc.c: lo que diga Settings > Power */
void lock_output_gone(Output *o);
void lock_locked(void);             /* misc.c: ya se ve bloqueado (suelta la espera de la suspension) */
void lock_fallback(void);           /* misc.c: sin ext-session-lock, swaylock */
void surf_lock(Surf *f, Output *o, struct ext_session_lock_v1 *lk);
/* draw.c: letra grande (reloj de la pantalla de bloqueo) */
int text_px(Ctx *c, int px, bool light, int x, int y, int h, uint32_t argb, const char *s);
int text_px_width(Ctx *c, int px, bool light, const char *s);
void text_px_reset(void);

/* desk.c: iconos del escritorio */
void desk_init(void);
void desk_screen(void);
void desk_reload(void);
void desk_redraw(void);
void desk_output_gone(Output *o);
void desk_command(const char *what);
bool desk_dnd_enter(Surf *f, int x, int y, struct wl_data_offer *o, uint32_t serial, bool uris);
void desk_dnd_motion(int x, int y);
bool desk_dnd_drop(struct wl_data_offer *o);
void desk_dnd_leave(void);
void desk_kfocus(struct wl_surface *s, bool in);
bool desk_wants_kb(void);
bool unfocus_windows(void);
bool bar_win_active(void);
bool desk_key(uint32_t sym, const char *utf8);
