#pragma once
#include "shell.h"

/* ---------- portapapeles: cada copia se guarda con cliphist (Win+V) ---------- */
typedef struct { struct ext_data_control_offer_v1 *o; char *mime[48]; int n; } Offer;
/* Como en Windows, lo copiado sigue disponible aunque se cierre la app de donde vino.
 * - Solo se actua si el portapapeles queda VACIO un rato (las apps lo vacian un instante al copiar).
 * - Se ofrece exactamente la ultima entrada guardada (su id de cliphist) y con su tipo real:
 *   un texto nunca se pega como imagen ni al reves. No se guarda nada en memoria. */
#define MARK "application/x-labwc-shell-restore" /* reconoce nuestra propia oferta */

/* system/one_shot.c */
void hold_released(void *p, struct wl_buffer *b);
struct wl_buffer *one_shot(int w, int h, bool half, uint32_t **px);

/* system/wallpaper.c */
int name_reply(sd_bus_message *m, void *u, sd_bus_error *e);

/* system/inhibit.c */
enum { MEDIA_SOUND = 1, MEDIA_VIDEO };
int media_playing(int wait);
void screensaver_init(void);

/* system/logind.c */
int logind_call(const char *method, sd_bus_message **r);
int logind_inhibit(const char *what, const char *why, const char *mode);

/* system/power.c */
void take_power_key(void);

/* system/lid.c */
void lid_awake(void);

/* system/screens.c */
bool lid_shut(void);

/* system/sleep.c */
void take_inhibitor(void);
void screens_dark(void); /* ya se apagaron todas las pantallas */
int prepare_sleep(sd_bus_message *m, void *u, sd_bus_error *e);
int lock_signal(sd_bus_message *m, void *u, sd_bus_error *e);

/* system/screens_power.c */
void screens_power(bool on);

/* system/clipboard.c */
extern struct ext_data_control_device_v1 *clip_dev;
extern sd_event_source *clip_restore_timer;
extern Offer *clip_offer;
bool offer_has(Offer *f, const char *m);
char *cliphist_found(const char *name);
