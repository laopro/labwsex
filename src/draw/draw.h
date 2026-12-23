#pragma once
#include "shell.h"

#define NBIG 10

/* draw/rects.c */
pixman_color_t color(uint32_t argb);

/* draw/text.c */
uint32_t utf8_next(const char **p);
struct fcft_font *font_open(int px, bool light);
int width_px(struct fcft_font *f, const char *s, const char *end);
void font_glyphs(pixman_image_t *img, struct fcft_font *f, int x, int base, const char *s, const char *end, pixman_image_t *src);

/* draw/fonts.c */
extern struct fcft_font *font_cache[4]; /* una sola fuente por escala */
extern char *font_name; /* familias + suavizado: lo que se le pide a fcft */
void fonts_need(const char *s);

/* draw/images.c */
void image_tint(pixman_image_t *img);
pixman_image_t *jpeg_icon(const char *path, const uint8_t *buf, size_t len, int px);

/* draw/icon_theme.c */
char *ini_get(const char *text, const char *section, const char *key);
char *icon_path(const char *name, int px, const char *extra);
