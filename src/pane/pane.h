#pragma once
#include "shell.h"

/* R_STEPS: deslizador con paradas (modo de energia);
 * R_HEAD: renglon que despliega una lista (dispositivo de sonido); R_LINK: texto azul; R_BTNS: botones a la derecha;
 * R_CAL: el mes del calendario; R_GROUP, R_CARD y R_TILES: app, aviso y cuadros del Centro de actividades */
enum { R_TITLE, R_TEXT, R_SLIDER, R_CHOICE, R_SEP, R_TOGGLE, R_ITEM, R_BUTTON, R_ENTRY, R_STEPS, R_HEAD, R_LINK, R_BTNS, R_CAL, R_GROUP, R_CARD, R_TILES };
typedef struct {
  int k, id, val;
  int y, h; /* lugar (y sin desplazar; en el pie, desde su inicio) */
  bool on, muted, busy, off; /* off: se ve apagada y no responde */
  char text[96], sub[160], icon[64], data[160];
} Row;
struct PaneState {
  int kind, n, hover, drag, scroll;
  int hpart;               /* que boton de la fila esta bajo el puntero (R_BTNS) */
  int body_h, foot, foot_h; /* alto de lo que se desplaza; primera fila del pie (n: no hay) y su alto */
  bool expand, expand_in;  /* lista de salidas / de microfonos desplegada */
  char sel[96];            /* red Wi-Fi o aparato Bluetooth desplegado */
  Surf surf, *bar;
  int h;
  Row *r; /* MAXROWS filas, solo mientras el panel esta abierto */
  char status[192];
  /* bateria */
  char bl[64];
  long bl_max;
  /* Wi-Fi */
  char asking[96], pw[128];
  bool show_pw;
  sd_event_source *clock_timer;
  int selected_date;
  uint32_t note; /* aviso desplegado */
  int cal; /* calendario: meses desde el actual */
};
#define PW (P.kind == PANE_NOTIF ? 396 : 360)
#define PAD 12
#define VAL_W 46
#define CAL_HEAD 52
#define CAL_WD 36
#define CAL_CELL 42
#define CAL_CW ((PW - 2 * PAD) / 7)
#define NM "org.freedesktop.NetworkManager"
/* Salidas fisicas de las tarjetas. Una tele por HDMI no aparece como "sink" hasta cambiar el perfil
 * de la tarjeta, asi que las que no estan en el perfil activo se ofrecen aparte (como en Windows). */
typedef struct { char card[96], port[64], label[64], tv[64], profile[96]; int prio; bool usable, active; } Out;
/* ================= Wi-Fi (NetworkManager por D-Bus: abrir el panel no lanza ningun proceso) ================= */
typedef struct { char ssid[96]; int signal; bool use, secured; } Net;

/* pane/pane.c */
void pane_act(Row *r, int part);
extern struct PaneState P;
int body_view(void);
int row_y(int i);
int row_at(int y);
void pane_row_dirty(int i); /* redibujar solo esa fila (-1: ninguna) */
Row *row_add(int k, int id, const char *t, const char *s);
void pane_say(const char *s);
void pane_status(void); /* las filas con lo que dijo pane_say, en varios renglones si no cabe */
int btn_w(const char *label);
void pane_rebuild(void);

/* pane/battery.c */
void battery_rows(void);
void set_brightness(int pct);
void battery_act(Row *r, int part);

/* pane/notifications.c */
void notif_rows(void);
void notif_act(Row *r, int part);
int note_card_h(Row *r);
int notif_part(Row *r, int x, int y); /* aviso: 1 flecha, 2 X, 3 engrane; app: 2 X; cuadros: cual (1 a 4) */
void paint_group(Ctx *c, Row *r, int y, bool hot);
void paint_card(Ctx *c, Row *r, int y, bool hot);
void paint_tiles(Ctx *c, Row *r, int y, bool hot);

/* pane/calendar.c */
void cal_clock(Ctx *c, int y);
void cal_rows(void);
void cal_paint(Ctx *c, int y);
int cal_part(int x, int y);
void cal_act(Row *r, int part);

/* pane/project.c */
void proj_glyph(Ctx *c, int x, int y, int mode, uint32_t col, uint32_t bg);
void proj_rows(void);
void proj_query(void);
void proj_act(Row *r, int part);

/* pane/language.c */
void language_rows(void);
void language_act(Row *r, int part);

/* pane/sound.c */
extern Out *sound_outs; /* 24, se piden al leer las tarjetas y se sueltan al cerrar */
extern int sound_nouts;
void audio_clear(void);
void audio_refresh(void);
void sound_rows(void);
extern bool vol_unmute[3];
void sound_set(int id, int v);
void sound_act(Row *r, int part);

/* pane/bluetooth.c */
void bt_rows(void);
void bt_act(Row *r, int part);

/* pane/wifi.c */
extern char *wifi_known; /* "nmcli connection show": solo al desplegar una red (para Olvidar / reconectar) */
extern Net *wifi_nets; /* redes visibles, sin repetir, la conectada primero y luego por senal */
extern int wifi_nnets;
extern uintptr_t wifi_epoch;
void wifi_query(bool fresh);
void wifi_rows(void);
void wifi_send(void);
void wifi_act(Row *r, int part);

/* pane/input.c */
void pane_press(Surf *f, int x, int y, uint32_t button, uint32_t serial);
void pane_release(Surf *f, int x, int y, uint32_t button);
void pane_motion(Surf *f, int x, int y);
void pane_leave(Surf *f);
void pane_scroll(Surf *f, int x, int y, int dir);
void pane_scroll_px(Surf *f, int x, int y, int px);

/* pane/paint.c */
int slider_x0(Row *r);
int slider_w(Row *r);
void pane_paint(Surf *f, Ctx *c);
