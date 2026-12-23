#pragma once
#include "shell.h"

typedef struct {
  char *id, *name, *generic, *exec, *icon, *keywords, *path; /* path: su .desktop (acciones del clic derecho) */
  bool term, setting; /* setting: una pagina de Settings, solo sale al buscar */
  int uses, score;
} App;
typedef struct {
  char *text, *line; /* line: linea de cliphist o ruta del anclado */
  bool pin, image;
  pixman_image_t *thumb;
  bool tried;
} Clip;
struct LauncherState {
  bool open;
  int mode, sel, top, hover;
  int off; /* Inicio: pixeles bajados dentro del renglon de arriba (desplazamiento fino) */
  double acc;
  Surf surf;
  char q[128], msg[160];
  int *idx, nidx;
  App *apps;
  int napps, app_capacity;
  Clip *clips;
  int nclips;
  /* menu Inicio (Windows 10): barra lateral, lista con letras y mosaicos anclados */
  struct { int app; char letter; } *ent; /* app = -1: encabezado */
  int nent;
  struct { int app, c, r; } *pins; /* mosaicos anclados: app y casilla (columna, fila) */
  int npins, ttop, tcols, rows;    /* desplazamiento, columnas de mosaicos y alto (renglones), a gusto */
  int drag, dx, dy, px, py;        /* mosaico que se arrastra (-1 ninguno), donde se agarro y donde va */
  bool pressing, moving;
  int resizing;                    /* 1 ancho (columnas), 2 alto */
  bool grid, kbd;           /* cuadricula de letras, se movio con el teclado */
  int hz, hi;               /* bajo el puntero: zona e indice */
  int hx;                   /* Win+V: x del puntero (para el boton "...") */
  int pop_n, pop_x, pop_y, pop_app, pop_id[16]; /* menu chico dentro del Inicio (energia, anclar, acciones de la app) */
  const char *pop_lbl[16];
  char *pop_name[8], *pop_exec[8]; /* acciones del .desktop (Sober: Settings; Firefox: New Window...) */
  int pop_nact;
};
#define PAD 10
#define SEARCH_H 40
#define MSG_H 26
#define CLIP_HEAD 44
#define RAIL_W 48
#define SROW 36
#define TILE 100
#define TGAP 4
#define TCOLS L.tcols
#define EDGE 6
/* ================= menu Inicio como Windows 10 =================
 * Todo se dibuja en la misma superficie (los menus chicos de energia y anclar tambien): nada de procesos ni ventanas
 * extra, y al cerrar se suelta la lista, los anclados y los iconos. */
enum { Z_NONE, Z_LIST, Z_RAIL, Z_TILE, Z_GRID, Z_POP };
/* barra lateral: solo iconos (usuario, Settings y apagar), sin menu que se despliega */
enum { R_USER, R_SETTINGS, R_POWER, R_N };
enum { ANY, APPS, FILES, FOLDERS, SETTINGS, NTABS };
typedef struct {
  App *app;
  char *path;
  int kind;
} Match;
struct SearchState {
  Match *items;
  int n, sel, top, tab, hot;
  sd_event_source *timer;
  bool pending;
  uintptr_t generation;
};

/* launcher/launcher.c */
extern struct LauncherState L;
int rows_visible(void);
int launcher_row_h(void);
bool has_search(void);
int list_y(void);
int start_rows(void);
void launcher_fit(int *w, int *h);
int launcher_width(void);
int launcher_height(void);
extern const char *const power_items[6][3];
void launcher_refilter(void);
void launcher_activate(void);
void run_selected_app(void);
void launcher_move_sel(int d);
void reload_clips_keep(void);

/* launcher/apps.c */
App *app_new(void);
extern int app_watch;
extern sd_event_source *app_expiry;
void release_apps(void);
int expire_apps(sd_event_source *src, uint64_t t, void *data);
void load_apps(void);
bool ci_has(const char *s, const char *q);
int app_score(App *a);
int cmp_app(const void *x, const void *y);
void app_exec(const char *exec, bool term);
void app_launch(App *a);

/* launcher/app_actions.c */
void pop_free_actions(void);
void load_actions(App *a);

/* launcher/clips.c */
extern bool thumb_busy, clip_loading;
void clips_free(void);
void load_clips(void);
void clip_thumb(Clip *c, int px);
void clip_use(Clip *c);
void clip_delete(Clip *c);
void clip_pin(Clip *c);
void clip_clear_all(void);
void clip_menu(Surf *f, int r, int x, int y);

/* launcher/list_paint.c */
void app_icon(Ctx *c, const char *name, int x, int y, int px);
void list_paint(Surf *f, Ctx *c);

/* launcher/shutdown.c */
extern bool power_list;
extern int power_focus, power_hover;
int power_hit(int x, int y);
void shutdown_paint(Ctx *c);

/* launcher/start.c */
extern const char *const rail_items[R_N];
void pwr_run(int i);
int pin_at(int c, int r);
void load_pins(void);
void save_pins(void);
int tile_pin_of(int app);
void reflow_pins(void);
int start_list_rows(void);
bool ent_is_app(int e);
void start_build(void);
void start_move(int d);
void pop_open(int x, int y, int app);
void pop_act(int k);
void rail_act(int i);
int rail_y(int i);
int start_hit(int x, int y, int *idx);

/* launcher/start_paint.c */
extern const char letter_grid[28];
void start_paint(Surf *f, Ctx *c);

/* launcher/start_input.c */
void tile_cell(int x, int y, int *c, int *r);
void start_motion(int x, int y);
void start_press(int x, int y, uint32_t button);
void start_release(int x, int y);
void start_wheel(int x, int y, int dir);
bool start_key(uint32_t sym, const char *utf8);

/* launcher/search.c */
extern struct SearchState search;
void search_reset(void);
void search_build(int tab);
int search_rows(void);
void search_move(int delta);
void search_open(int action);
int search_hit(int x, int y);
void search_press(int hit);
void search_paint(Surf *f, Ctx *c);

/* launcher/list_input.c */
void list_motion(Surf *f, int x, int y);
void list_leave(Surf *f);
void list_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
void list_release(Surf *f, int x, int y, uint32_t button);
void list_scroll_px(Surf *f, int x, int y, double px);
void list_scroll(Surf *f, int x, int y, int dir);
void launcher_closed(Surf *f);

/* launcher/app_usage.c */
char *counts_path(void);
void load_settings(void);
void save_use(App *a);
