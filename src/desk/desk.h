#pragma once
#include "shell.h"

#define CW 76   /* celda, como Windows 10 con iconos medianos */
#define CH 102
#define ICON 48
#define GX 0
#define GY 5
typedef struct Item {
  Surf surf;  /* primero: los eventos llegan con el Surf */
  char *file; /* nombre dentro de la carpeta; NULL = Papelera */
  char *label, *icon, *icon2, *exec, *url;
  /* thumb: imagen/video/PDF, se intenta su miniatura */
  /* was: seleccionado antes de encerrar con el raton */
  bool dir, app, term, sel, hover, keep, was, thumb;
  pixman_image_t *thumbnail;
  struct timespec thumb_ctime;
  ino_t thumb_ino;
  dev_t thumb_dev;
  int thumb_px, thumb_pending;
  int col, row; /* celda; -1 sin lugar todavia */
  int x, y;     /* posicion actual en px (cambia al arrastrar) */
  int sx, sy;   /* donde estaba al empezar a arrastrar */
  bool mv;      /* se esta arrastrando (con los demas seleccionados) */
  long long sk; /* al ordenar: su tamano o fecha */
  bool tmp;     /* lugar prestado: su lugar guardado no cabe ahora (pantalla mas chica); no se guarda encima */
} Item;
struct DeskState {
  Item **it;
  int n;
  char *dir, *trash, *db;
  Output *out;
  int cols, rows;
  bool scanned, kfocus, trash_full;
  struct Item *kitem; /* icono con el teclado */
  sd_event_source *refocus_t;
  sd_event_source *timer, *leave_t, *thumb_timer;
  Item *last; uint64_t last_ms; /* doble clic */
  Item *drag; int gx0, gy0; bool moving;
  uint32_t serial; /* del clic: para empezar a arrastrar hacia otras apps */
};
struct RenameState {
  Item *it;
  char s[256];
  int cur, a, b; /* cursor y seleccion (bytes) */
  Surf box, catcher;
  struct wp_viewport *vp;
};
/* ---------- raton ---------- */
/* ---------- menu de un icono ---------- */
enum { K_ANY = 1, K_DIR = 2, K_ARCHIVE = 4, K_IMAGE = 8, K_PROG = 16, K_LOCKED = 32, K_APP = 64, K_LAUNCHER = 128 }; /* LOCKED, LAUNCHER: sin permiso */
enum { PROG_SCRIPT = 1, PROG_ELF };
#define SEL_MIMES 12
/* orden de sh con los archivos en "$@" y ~/.config/labwc en "$0". each: una vez por archivo; wait: su salida es un error; sub: en el submenu */
typedef struct { char *sh, *icon; const char *what; bool each, wait, sub; } SelCmd;
typedef struct {
  Item *it; /* el del clic */
  char **path, *mime[SEL_MIMES]; /* tipos distintos */
  int n, nmime, ncmd, nm;
  unsigned kinds; /* las clases que cumplen todos */
  SelCmd *cmd;
  MItem *m;
} Sel;
#define sel_cmd(s, label, sh, ...) sel_cmd_add(s, label, sh, (SelCmd){__VA_ARGS__})

/* desk/desk.c */
extern struct DeskState D;
extern struct RenameState rename_st;
char *item_path(Item *t);

/* desk/positions.c */
void mkdirs(const char *p);
bool db_get(const char *name, int *c, int *r);
void db_put(const char *name, int c, int r);
void db_save(void);

/* desk/items.c */
extern char *mime_globs, *mime_generic; /* /usr/share/mime: se leen al revisar la carpeta y se sueltan */
char *mime_of(const char *name);
bool item_fill(Item *t, bool force);
pixman_image_t *item_img(Item *t, int px);
void item_hide(Item *t);
void item_place(Item *t, int x, int y);
void item_show(Item *t);
void item_free(Item *t);

/* desk/grid.c */
Item *item_at(int c, int r, Item *skip);
void grid_layout(void);
void nearest_free(Item *t, int c, int r);
void cell_of(Item *t, int *c, int *r);

/* desk/scan.c */
bool item_alive(Item *t);
Item *item_find(const char *file);
void rescan(bool force);
int on_dir(sd_event_source *s, const struct inotify_event *e, void *u);
int on_trash(sd_event_source *s, const struct inotify_event *e, void *u);

/* desk/open.c */
void item_open(Item *t);

/* desk/trash.c */
void trash_check(void);
void trash_selected(void);
void emptied(int status, void *data);

/* desk/rename.c */
void rename_start(Item *t);
void rename_end(void);
void rename_commit(void);
void rename_key(uint32_t sym, const char *u);

/* desk/kinds.c */
int prog_kind(const char *path);
char *file_mime(const Item *t, const char *path);
unsigned file_kinds(const Item *t, const char *path, const char *mime, bool one);

/* desk/open_with.c */
void openwith_add(Sel *s);

/* desk/actions.c */
void actions_add(Sel *s, bool low);
void thunar_actions_add(Sel *s);

/* desk/item_menu.c */
MItem *sel_item(Sel *s, const char *label, int id);
void sel_cmd_add(Sel *s, const char *label, const char *sh, SelCmd c);
void item_menu(Item *t, int x, int y);

/* desk/mouse.c */
void select_only(Item *t);
void items_drop(Item *t);
int refocus_fire(sd_event_source *s, uint64_t t, void *u);
void item_press(Surf *f, int x, int y, uint32_t b, uint32_t serial);
void item_motion(Surf *f, int x, int y);
void item_release(Surf *f, int x, int y, uint32_t b);
void item_leave(Surf *f);
void band_end(void);
void wall_input(Output *o, bool on);

/* desk/desk_menu.c */
char *xml_value(const char *start, const char *end, const char *prefix, char stop);
int item_top_offset(void);
void desk_menu(int x, int y);

/* desk/keys.c */
bool is_item(Surf *f);

/* desk/sort.c */
void sort_items(Item **items, int by);
void desk_sort(int by);

/* desk/dnd.c */
bool drag_start(Item *t);

/* desk/files.c */
void run_files(const char *arg);
void copy_selected(bool cut);
void cut_sel(void);
