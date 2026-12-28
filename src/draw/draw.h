#pragma once
#include "shell.h"

#define NBIG 10
#define FONT "Selawik,Noto Sans" /* la de Windows (Segoe UI) en version libre: viene en fonts/ */

/* draw/rects.c */
pixman_color_t color(uint32_t argb);

/* draw/text.c */
uint32_t utf8_next(const char **p);
struct fcft_font *font_open(int px, const char *weight); /* NULL: normal */
int width_px(struct fcft_font *f, const char *s, const char *end);
int font_glyphs(pixman_image_t *img, struct fcft_font *f, int x, int base, const char *s, const char *end, pixman_image_t *src);

/* draw/fonts.c */
extern struct fcft_font *font_cache[F_NKIND][4]; /* por tipo de letra y escala */
extern char *font_name; /* familias + suavizado: lo que se le pide a fcft */
void fonts_need(const char *s);

/* draw/images.c */
void image_tint(pixman_image_t *img);
pixman_image_t *jpeg_icon(const char *path, const uint8_t *buf, size_t len, int px);

/* draw/icon_theme.c */
char *ini_get(const char *text, const char *section, const char *key);
char *icon_path(const char *name, int px, const char *extra);
