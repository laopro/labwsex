/* screen/screen.h: lo que comparten los archivos del recortador */
#pragma once
#include "shell.h"

/* una ventana dentro de la imagen de una pantalla, en pixeles reales. tx, ty: marco y barra de titulo, por fuera de x, y.
 * vis: que celdas de vw x vh se ven (free); q: que parte de sus bordes se ve, la de enfrente completa */
#define CELL 16
typedef struct { int x, y, w, h, vw, vh, tx, ty; float q; uint8_t *vis; } Found;

/* screen/snip_find.c */
bool snip_find(const Grab *s, const Grab *win, int sc, Found *r); /* s: la pantalla, a escala sc. Los dos sin bgr y con alfa ff */
int snip_frames(const Grab *s, int sc, Found *r, int max);
