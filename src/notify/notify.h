#pragma once
#include "shell.h"

/* como el aviso de Windows 10: nombre de la app arriba (con x al pasar), icono grande a la izquierda,
 * titulo en blanco, texto en gris y los botones a lo ancho abajo */
#define W_NOTE 364
#define PAD 16
#define ICON 48
#define GAP 8
#define HEAD 34   /* renglon del nombre de la app */
#define BTN_H 32
#define X_W 40    /* boton x */
#define ACT_X -2  /* hover_act: sobre la x */
#define MAX_SHOWN 5
#define MAX_KEPT 40 /* los que esperan turno para verse */
typedef struct Note {
  struct Note *next;
  uint32_t id;
  char *app, *summary, *body, *icon, *entry, *sync;
  char **actions; /* pares clave, texto */
  int nactions;
  int value; /* barra de progreso, -1 sin ella */
  bool osd;
  pixman_image_t *img; /* imagen propia del aviso */
  int img_px;
  uint8_t *raw; /* RGBA, ya reducida */
  int rw, rh;
  sd_event_source *timer;
  int y, h; /* posicion dentro de la superficie */
} Note;
typedef struct Hist { struct Hist *next; uint32_t id; char *app, *summary, *body, *icon, *entry; time_t when; } Hist;
/* como el de Windows 10: caja angosta arriba a la izquierda, barra vertical, numero y el icono (dibujado aqui,
 * con trazo blanco como los de Windows) abajo */
#define OSD_W 65
#define OSD_H 140

/* notify/notify.c */
extern Note *notes; /* visibles, el mas nuevo primero */
extern uint32_t next_id;
uint32_t note_id(uint32_t replaces);

/* notify/popups.c */
extern Surf popup_stack, osd;
char *text_plain(const char *s);
pixman_image_t *note_icon(Note *n, int px);
void popups_relayout(void);
void note_close(Note *n, uint32_t reason);
uint32_t popup_show(Note *n, uint32_t replaces, int timeout, bool urgent);

/* notify/history.c */
void note_free(Note *n);
bool app_muted(const char *app);
void history_trim(int limit);
void history_add(Note *n);
void history_load(void);

/* notify/osd.c */
void osd_paint(Surf *f, Ctx *c);

/* notify/service.c */
extern const sd_bus_vtable NOTIF_VT[8];
int take_name(sd_event_source *src, uint64_t t, void *u);
