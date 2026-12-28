#pragma once
#include "shell.h"

typedef struct {
  char *id, *name, *generic, *exec, *icon, *keywords, *path; /* path: su .desktop (acciones del clic derecho) */
  bool term;
  int uses;
} App;
typedef struct {
  char *text, *line; /* line: linea de cliphist o ruta del anclado */
  bool pin, image;
  pixman_image_t *thumb;
  bool tried;
} Clip;
struct LauncherState {
  /* lo que usan todos los modos */
  bool open;
  int mode, sel, top;
  int off;                  /* pixeles bajados dentro del renglon de arriba (desplazamiento fino) */
  int acc;
  bool kbd;                 /* se movio con el teclado: marcar el elegido */
  Surf surf;
  void (*key)(uint32_t sym, const char *utf8);
  char q[128];
  /* Win+V */
  Clip *clips;
  int nclips, *idx, nidx;   /* idx: los que se ven (escribir filtra) */
  int hover, hx;            /* renglon bajo el puntero (-2: "Clear all") y su x (boton "...") */
  /* Inicio */
  App *apps;
  int napps, app_capacity;
  struct { int app; char letter; } *ent; /* renglones de la lista; app = -1: encabezado */
  int nent;
  struct { int app, c, r; } *pins; /* mosaicos anclados: app y casilla (columna, fila) */
  bool no_tiles;                   /* encogido hasta dejar solo la lista */
  int npins, ttop, tcols, rows;    /* desplazamiento, columnas de mosaicos y alto (renglones), a gusto */
  int drag, dx, dy, px, py;        /* mosaico que se arrastra (-1 ninguno), donde se agarro y donde va */
  bool moving;
  int resizing;                    /* 1 ancho (columnas), 2 alto */
  bool grid;                       /* cuadricula de letras */
  int hz, hi;                      /* bajo el puntero: zona e indice */
};
#define PAD 10
#define RAIL_W 48
#define SROW 36
#define START_H(rows) (2 * PAD + 8 + (rows) * SROW) /* 17 renglones: los 640 de Windows 10; 10, lo mas chico que deja */
enum { ROWS_MIN = 10, ROWS_STD = 17, ROWS_MAX = 24 };
#define TILE 100
#define TGAP 4
enum { Z_NONE, Z_LIST, Z_RAIL, Z_TILE, Z_GRID, Z_POP };
enum { R_USER, R_SETTINGS, R_POWER, R_N }; /* barra lateral: solo iconos, sin menu que se despliega */
enum { POP_POWER = -1, POP_USER = -2 };    /* el menu chico; con un indice de app, el de esa app */
enum { ANY, APPS, FILES, FOLDERS, SETTINGS, NTABS };
typedef struct {
  int kind, score;
  const char *name;
  App *app;         /* APPS */
  const char *page; /* SETTINGS */
  char *path;       /* FILES y FOLDERS */
} Match;
struct SearchState {
  Match *items;
  int n, sel, top, tab, hot;
  bool pending; /* los archivos llegan despues */
};

/* launcher/launcher.c */
extern struct LauncherState L;
void launcher_fit(int *w, int *h);
void scrollbar(Ctx *c, int x, int y, int h, int pos, int total);

/* launcher/apps.c */
void apps_load(void);
void apps_idle(void);
void app_exec(const char *exec, bool term);
void app_launch(App *a);
void app_used(App *a);

/* launcher/clips.c */
extern bool clip_loading;
void clips_load(void);
void clips_free(void);
void clip_thumb(Clip *c, int w, int h); /* pide la miniatura, de w x h como mucho */
void clip_use(Clip *c);
void clip_delete(Clip *c);
void clip_pin(Clip *c);
void clip_clear_all(void);
void clip_menu(Surf *f, int r, int x, int y);

/* launcher/clip_list.c */
void clips_open(int *w, int *h);
void clips_filter(void);

/* launcher/shutdown.c */
void shutdown_open(int *w, int *h);

/* launcher/start.c */
void start_open(int *w, int *h);
void start_free(void);
void start_resize(void);
int start_rows(void);
int rail_y(int i);
bool tile_rect(int t, int *x, int *y);
int tile_at_cell(int c, int r);
int tile_of(int app);
void tile_toggle(int app);
void tiles_columns(int n);
void pins_save_start(void);

/* launcher/start_paint.c */
extern const char letter_grid[28];
void start_paint(Surf *f, Ctx *c);

/* launcher/start_input.c */
void tile_cell(int x, int y, int *c, int *r);
void start_motion(Surf *f, int x, int y);
void start_leave(Surf *f);
void start_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
void start_release(Surf *f, int x, int y, uint32_t button);
void start_scroll(Surf *f, int x, int y, int px);
void start_key(uint32_t sym, const char *utf8);

/* launcher/start_pop.c */
bool pop_open(void);
void pop_show(int x, int y, int app);
void pop_close(void);
int pop_at(int x, int y);
void pop_run(int k);
void pop_key(uint32_t sym);
void pop_paint(Ctx *c);

/* launcher/search.c */
extern struct SearchState search;
void search_run(int tab);
void search_reset(void);
int search_actions(void);
void search_open(int action);

/* launcher/search_view.c */
void search_show(void);
