/* draw/thumbnails.c: miniaturas de archivos (cache estandar ~/.cache/thumbnails) */
#include "draw/draw.h"
#include <jpeglib.h>

/* ---------- miniaturas de archivos (escritorio) ----------
 * Primero la que ya hizo el gestor de archivos (~/.cache/thumbnails, estandar freedesktop: md5 de la URI).
 * Si no hay: JPG se decodifica a 1/8 con libjpeg; PNG/GIF/BMP solo si no es enorme. Videos y PDF solo de esa cache.
 * No se escribe nada: se queda en la cache de iconos en memoria (unos KB por archivo). */
static void md5(const uint8_t *m, size_t len, uint8_t out[16]) {
  static const uint32_t K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  static const uint8_t R[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  size_t n = ((len + 8) / 64 + 1) * 64;
  uint8_t *b = calloc(n, 1);
  if (!b) { memset(out, 0, 16); return; }
  memcpy(b, m, len);
  b[len] = 0x80;
  uint64_t bits = (uint64_t)len * 8;
  for (int i = 0; i < 8; i++) b[n - 8 + i] = bits >> (8 * i);
  for (size_t o = 0; o < n; o += 64) {
    uint32_t w[16], a = h[0], bb = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 16; i++) w[i] = b[o + i * 4] | b[o + i * 4 + 1] << 8 | b[o + i * 4 + 2] << 16 | (uint32_t)b[o + i * 4 + 3] << 24;
    for (int i = 0; i < 64; i++) {
      uint32_t f; int g;
      if (i < 16) { f = (bb & c) | (~bb & d); g = i; }
      else if (i < 32) { f = (d & bb) | (~d & c); g = (5 * i + 1) & 15; }
      else if (i < 48) { f = bb ^ c ^ d; g = (3 * i + 5) & 15; }
      else { f = c ^ (bb | ~d); g = (7 * i) & 15; }
      uint32_t t = d, x = a + f + K[i] + w[g];
      int r = R[(i >> 4) * 4 + (i & 3)];
      d = c; c = bb; bb = bb + (x << r | x >> (32 - r)); a = t;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d;
  }
  free(b);
  for (int i = 0; i < 16; i++) out[i] = h[i / 4] >> (8 * (i % 4));
}
static pixman_image_t *thumb_load(const char *path, int px, time_t mt) {
  char uri[4200], *u = uri, tp[4400];
  u += sprintf(u, "file://");
  for (const unsigned char *c = (const unsigned char *)path; *c && u < uri + sizeof uri - 4; c++) /* como g_filename_to_uri */
    if (isalnum(*c) || strchr("-_.!~*'()/:@&=+$,", *c)) *u++ = *c; else u += sprintf(u, "%%%02X", *c);
  *u = 0;
  uint8_t d[16];
  md5((const uint8_t *)uri, strlen(uri), d);
  char hex[33];
  for (int i = 0; i < 16; i++) sprintf(hex + i * 2, "%02x", d[i]);
  const char *xc = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  const char *dirs[2] = {px <= 128 ? "normal" : "large", px <= 128 ? "large" : "normal"};
  for (int i = 0; i < 2; i++) {
    if (xc && *xc) snprintf(tp, sizeof tp, "%s/thumbnails/%s/%s.png", xc, dirs[i], hex);
    else snprintf(tp, sizeof tp, "%s/.cache/thumbnails/%s/%s.png", home ? home : "", dirs[i], hex);
    struct stat ts;
    if (stat(tp, &ts) == 0 && ts.st_mtime >= mt) { pixman_image_t *img = icon_load_file(tp, px); if (img) return img; }
  }
  const char *e = strrchr(path, '.');
  if (!e) return NULL;
  if (!strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg") || !strcasecmp(e, ".jpe")) return jpeg_icon(path, NULL, 0, px);
  if (strcasecmp(e, ".png") && strcasecmp(e, ".gif") && strcasecmp(e, ".bmp")) return NULL;
  return icon_load_file(path, px);
}
pixman_image_t *thumb_create(const char *path, int px) {
  struct stat st;
  if (!path || stat(path, &st) < 0 || !S_ISREG(st.st_mode)) return NULL;
  pixman_image_t *img = thumb_load(path, px, st.st_mtime);
  if (img && pixman_image_get_format(img) == PIXMAN_a8r8g8b8) { /* foto opaca: un marco fino y oscuro, que no se pierda en fondos claros */
    uint32_t *d = pixman_image_get_data(img);
    int w = pixman_image_get_width(img), h = pixman_image_get_height(img), st4 = pixman_image_get_stride(img) / 4, x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        if (d[y * st4 + x] >> 24) { x0 = MIN(x0, x); x1 = MAX(x1, x); y0 = MIN(y0, y); y1 = MAX(y1, y); }
    if (x1 > x0 + 2 && y1 > y0 + 2 && (d[y0 * st4 + x0] >> 24) == 255 && (d[y1 * st4 + x1] >> 24) == 255)
      for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
          if (x == x0 || x == x1 || y == y0 || y == y1) {
            uint32_t q = d[y * st4 + x];
            d[y * st4 + x] = 0xff000000u | ((q >> 16 & 0xff) * 2 / 5) << 16 | ((q >> 8 & 0xff) * 2 / 5) << 8 | (q & 0xff) * 2 / 5;
          }
  }
  return img;
}
