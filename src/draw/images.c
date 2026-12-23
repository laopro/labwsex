/* draw/images.c: cargar SVG, PNG y JPG escalados; logo de Inicio */
#include "draw/draw.h"
#include <setjmp.h>
#include <jpeglib.h>
#include <dlfcn.h>
#include <png.h>
#include "vendor/nanosvg.h"
#include "vendor/nanosvgrast.h"

static uint32_t *load_jpeg_lib(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph);

/* ---------- imagenes ---------- */
/* src leida k veces mas grande o mas chica; al reducir promedia, para que no salga dentada */
static void set_scale(pixman_image_t *src, double kx, double ky, int bits) {
  pixman_transform_t t;
  pixman_transform_init_scale(&t, pixman_double_to_fixed(kx), pixman_double_to_fixed(ky));
  pixman_image_set_transform(src, &t);
  if (kx > 1 || ky > 1) {
    int n;
    pixman_fixed_t *p = pixman_filter_create_separable_convolution(&n, pixman_double_to_fixed(kx), pixman_double_to_fixed(ky), PIXMAN_KERNEL_BOX,
                                                                   PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, PIXMAN_KERNEL_BOX, bits, bits);
    pixman_image_set_filter(src, PIXMAN_FILTER_SEPARABLE_CONVOLUTION, p, n);
    free(p);
  } else pixman_image_set_filter(src, PIXMAN_FILTER_BILINEAR, NULL, 0);
}
static pixman_image_t *scaled(pixman_image_t *src, int sw, int sh, int dw, int dh) {
  pixman_image_t *dst = pixman_image_create_bits(PIXMAN_a8r8g8b8, dw, dh, NULL, 0);
  if (!dst) return NULL;
  set_scale(src, (double)sw / dw, (double)sh / dh, 2);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, dst, 0, 0, 0, 0, 0, 0, dw, dh);
  return dst;
}
void image_tint(pixman_image_t *img) { /* los iconos simbolicos se pintan del color del texto */
  uint32_t *d = pixman_image_get_data(img);
  for (int i = pixman_image_get_width(img) * pixman_image_get_height(img) - 1; i >= 0; i--) {
    uint32_t a = d[i] >> 24, v = 0xe6 * a / 255;
    d[i] = a << 24 | v << 16 | v << 8 | v;
  }
}
static pixman_image_t *from_rgba(uint8_t *rgba, int w, int h, int px) {
  uint32_t *d = (uint32_t *)rgba;
  for (int i = 0; i < w * h; i++) {
    uint8_t *p = rgba + i * 4;
    uint32_t a = p[3];
    d[i] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | (p[2] * a / 255);
  }
  pixman_image_t *src = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, d, w * 4);
  int dw = px, dh = px;
  if (w > h) dh = MAX(1, px * h / w); else dw = MAX(1, px * w / h);
  pixman_image_t *tmp = (w == dw && h == dh) ? (pixman_image_ref(src), src) : scaled(src, w, h, dw, dh);
  pixman_image_unref(src);
  pixman_image_t *out = pixman_image_create_bits(PIXMAN_a8r8g8b8, px, px, NULL, 0);
  if (tmp) {
    pixman_image_set_transform(tmp, NULL);
    pixman_image_composite32(PIXMAN_OP_SRC, tmp, NULL, out, 0, 0, 0, 0, (px - dw) / 2, (px - dh) / 2, dw, dh);
    pixman_image_unref(tmp);
  }
  return out;
}
static pixman_image_t *load_svg(const char *path, int px) {
  NSVGimage *img = nsvgParseFromFile(path, "px", 96.0f);
  if (!img) return NULL;
  pixman_image_t *out = NULL;
  if (img->width > 0 && img->height > 0) {
    float k = px / MAX(img->width, img->height);
    int w = MAX(1, (int)(img->width * k + .5f)), h = MAX(1, (int)(img->height * k + .5f));
    uint8_t *rgba = calloc((size_t)w * h, 4);
    NSVGrasterizer *r = nsvgCreateRasterizer();
    nsvgRasterize(r, img, 0, 0, k, rgba, w, h, w * 4);
    nsvgDeleteRasterizer(r);
    out = from_rgba(rgba, w, h, px);
    free(rgba);
  }
  nsvgDelete(img);
  return out;
}
/* icono de linea: trazos SVG en un cuadro de 20x20, de un color */
void icon_stroke(Ctx *c, const char *body, int x, int y, int px, uint32_t argb) {
  char svg[900];
  snprintf(svg, sizeof svg, "<svg width='20' height='20' fill='none' stroke='#%06x' stroke-width='1.1' stroke-linecap='round' stroke-linejoin='round'>%s</svg>", argb & 0xffffff, body);
  NSVGimage *img = nsvgParse(svg, "px", 96);
  NSVGrasterizer *r = nsvgCreateRasterizer();
  int n = px * c->s;
  uint8_t *rgba = calloc((size_t)n * n, 4);
  if (img && r && rgba) {
    nsvgRasterize(r, img, 0, 0, n / 20.0f, rgba, n, n, n * 4);
    pixman_image_t *im = from_rgba(rgba, n, n, n);
    if (im) { pixman_image_composite32(PIXMAN_OP_OVER, im, NULL, c->img, 0, 0, 0, 0, x * c->s, y * c->s, n, n); pixman_image_unref(im); }
  }
  free(rgba);
  if (r) nsvgDeleteRasterizer(r);
  if (img) nsvgDelete(img);
}
/* PNG de un archivo o de la memoria (path NULL), en el orden de bytes "format". Soltar con free */
static uint8_t *load_png(const char *path, const void *buf, size_t len, int format, int max, int *w, int *h) {
  png_image p = {.version = PNG_IMAGE_VERSION};
  uint8_t *px = NULL;
  if (path ? png_image_begin_read_from_file(&p, path) : png_image_begin_read_from_memory(&p, buf, len)) {
    p.format = format;
    p.flags |= PNG_IMAGE_FLAG_16BIT_sRGB; /* si no, los de 16 bits salen muy claros */
    if ((uint64_t)p.width * p.height <= (uint64_t)max && (px = malloc(PNG_IMAGE_SIZE(p))) && !png_image_finish_read(&p, NULL, px, 0, NULL)) { free(px); px = NULL; }
  }
  *w = p.width; *h = p.height;
  png_image_free(&p);
  return px;
}
static pixman_image_t *png_icon(const char *path, const void *buf, size_t len, int px) {
  int w, h;
  uint8_t *rgba = load_png(path, buf, len, PNG_FORMAT_RGBA, 9000000, &w, &h);
  pixman_image_t *out = rgba ? from_rgba(rgba, w, h, px) : NULL;
  free(rgba);
  return out;
}
pixman_image_t *icon_load_file(const char *path, int px) {
  if (!path || px <= 0 || px > 4096) return NULL;
  size_t n = strlen(path);
  if (n > 4 && !strcasecmp(path + n - 4, ".svg")) return load_svg(path, px);
  if ((n > 4 && !strcasecmp(path + n - 4, ".jpg")) || (n > 5 && !strcasecmp(path + n - 5, ".jpeg"))) { pixman_image_t *j = jpeg_icon(path, NULL, 0, px); if (j) return j; }
  return png_icon(path, NULL, 0, px);
}
pixman_image_t *icon_from_argb(int w, int h, const uint8_t *data, bool be, int px) {
  if (!data || w <= 0 || h <= 0 || (int64_t)w * h > 9000000) return NULL;
  uint8_t *rgba = malloc((size_t)w * h * 4);
  if (!rgba) return NULL;
  for (int i = 0; i < w * h; i++) {
    const uint8_t *s = data + i * 4;
    uint8_t *d = rgba + i * 4;
    if (be) { d[0] = s[1]; d[1] = s[2]; d[2] = s[3]; d[3] = s[0]; }
    else { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; }
  }
  pixman_image_t *out = from_rgba(rgba, w, h, px);
  free(rgba);
  return out;
}
/* JPEG con libjpeg-turbo: se decodifica ya reducido (1/2, 1/4, 1/8) a lo que pide la pantalla.
 * Una foto 4K para una pantalla 1080p ocupa 4 veces menos memoria y CPU al abrirla. */
struct jerr { struct jpeg_error_mgr m; jmp_buf jb; };
static void jexit(j_common_ptr c) { longjmp(((struct jerr *)c->err)->jb, 1); }
/* libjpeg se abre solo mientras decodifica y se suelta despues: no ocupa memoria el resto del tiempo */
static struct {
  typeof(jpeg_std_error) *std_error; typeof(jpeg_CreateDecompress) *create; typeof(jpeg_stdio_src) *stdio_src;
  typeof(jpeg_mem_src) *mem_src; typeof(jpeg_read_header) *read_header; typeof(jpeg_start_decompress) *start;
  typeof(jpeg_read_scanlines) *read_scanlines; typeof(jpeg_finish_decompress) *finish; typeof(jpeg_destroy_decompress) *destroy;
} J;
static void *jpeg_open(void) {
  void *h = dlopen(JPEG_LIB_VERSION >= 80 ? "libjpeg.so.8" : JPEG_LIB_VERSION >= 70 ? "libjpeg.so.7" : "libjpeg.so.62", RTLD_NOW | RTLD_LOCAL);
  if (!h) return NULL;
  void **f = (void **)&J;
  const char *n[] = {"jpeg_std_error", "jpeg_CreateDecompress", "jpeg_stdio_src", "jpeg_mem_src", "jpeg_read_header",
                     "jpeg_start_decompress", "jpeg_read_scanlines", "jpeg_finish_decompress", "jpeg_destroy_decompress"};
  for (size_t i = 0; i < sizeof n / sizeof *n; i++)
    if (!(f[i] = dlsym(h, n[i]))) { dlclose(h); return NULL; }
  return h;
}
static uint32_t *load_jpeg_src(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph) {
  if (!path && (!buf || len < 4 || buf[0] != 0xff || buf[1] != 0xd8)) return NULL;
  void *lib = jpeg_open();
  if (!lib) return NULL;
  uint32_t *r = load_jpeg_lib(path, buf, len, W, H, pw, ph);
  dlclose(lib);
  return r;
}
static uint32_t *load_jpeg_lib(const char *path, const uint8_t *buf, size_t len, int W, int H, int *pw, int *ph) {
  FILE *f = path ? fopen(path, "rbe") : NULL;
  if (path && !f) return NULL;
  struct jpeg_decompress_struct c;
  struct jerr e;
  uint32_t *volatile px = NULL;
  c.err = J.std_error(&e.m);
  e.m.error_exit = jexit;
  if (setjmp(e.jb)) { J.destroy(&c); if (f) fclose(f); free(px); return NULL; }
  J.create(&c, JPEG_LIB_VERSION, sizeof c);
  if (f) J.stdio_src(&c, f);
  else J.mem_src(&c, buf, len);
  if (J.read_header(&c, TRUE) != JPEG_HEADER_OK) longjmp(e.jb, 1);
  double k = MAX((double)W / c.image_width, (double)H / c.image_height); /* cuanto se reduce para cubrir */
  int den = 1;
  while (den < 8 && k * den * 2 <= 1) den *= 2; /* sin quedar mas chica que la pantalla */
  c.scale_num = 1; c.scale_denom = den;
  c.out_color_space = JCS_EXT_BGRX; /* = x8r8g8b8 en memoria: directo para pixman */
  c.dct_method = JDCT_ISLOW;
  if ((uint64_t)c.image_width * c.image_height > 128000000 ||
      (uint64_t)((c.image_width + den - 1) / den) * ((c.image_height + den - 1) / den) > 36000000) longjmp(e.jb, 1);
  J.start(&c);
  int w = c.output_width, h = c.output_height;
  px = malloc((size_t)w * h * 4);
  if (!px) longjmp(e.jb, 1);
  while (c.output_scanline < c.output_height) {
    JSAMPROW row = (JSAMPROW)(px + (size_t)c.output_scanline * w);
    J.read_scanlines(&c, &row, 1);
  }
  J.finish(&c);
  J.destroy(&c);
  if (f) fclose(f);
  *pw = w; *ph = h;
  return px;
}
/* icono o miniatura JPEG: x8r8g8b8 -> los bytes RGBA que espera from_rgba */
pixman_image_t *jpeg_icon(const char *path, const uint8_t *buf, size_t len, int px) {
  int w, h;
  uint32_t *d = load_jpeg_src(path, buf, len, px, px, &w, &h);
  if (!d) return NULL;
  uint8_t *b = (uint8_t *)d;
  for (int i = 0; i < w * h; i++) { uint32_t v = d[i]; b[i * 4] = v >> 16; b[i * 4 + 1] = v >> 8; b[i * 4 + 2] = v; b[i * 4 + 3] = 255; }
  pixman_image_t *out = from_rgba(b, w, h, px);
  free(d);
  return out;
}
bool image_cover(const char *path, pixman_image_t *dst) {
  int w, h, W = pixman_image_get_width(dst), H = pixman_image_get_height(dst);
  uint32_t *d = load_jpeg_src(path, NULL, 0, W, H, &w, &h);
  if (!d) d = (uint32_t *)load_png(path, NULL, 0, PNG_FORMAT_BGRA, 36000000, &w, &h); /* = x8r8g8b8 en memoria */
  if (!d) return false;
  pixman_image_t *src = pixman_image_create_bits(PIXMAN_x8r8g8b8, w, h, d, w * 4);
  double k = MAX((double)W / w, (double)H / h); /* cubrir la pantalla recortando */
  set_scale(src, 1 / k, 1 / k, 1);
  int ox = (int)((w * k - W) / 2), oy = (int)((h * k - H) / 2);
  pixman_image_composite32(PIXMAN_OP_SRC, src, NULL, dst, ox, oy, 0, 0, 0, 0, W, H);
  pixman_image_unref(src);
  free(d);
  return true;
}

/* Logo del boton de Inicio: sin los margenes transparentes y con su propia
   proporcion (alto px, ancho hasta maxw), para que el boton mida lo que mide
   el logo. Solo se guarda uno. */
pixman_image_t *logo_get(const char *name, int px, int maxw) {
  static pixman_image_t *img;
  static char key[600];
  char k[600];
  snprintf(k, sizeof k, "%s|%d|%d", name ? name : "", px, maxw);
  if (*key && !strcmp(k, key)) return img;
  if (img) pixman_image_unref(img);
  img = NULL;
  snprintf(key, sizeof key, "%s", k);
  if (!name || !*name || px < 1) return NULL;
  enum { B = 256 }; /* se carga grande y luego se reduce: nitido aunque tenga margenes */
  char *f = *name == '/' ? strdup(name) : icon_path(name, B, NULL);
  pixman_image_t *big = f ? icon_load_file(f, B) : NULL;
  free(f);
  if (!big) return NULL;
  uint32_t *d = pixman_image_get_data(big);
  int x0 = B, y0 = B, x1 = -1, y1 = -1;
  for (int y = 0; y < B; y++)
    for (int x = 0; x < B; x++)
      if ((d[y * B + x] >> 24) > 8) {
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
      }
  if (x1 >= 0) {
    int w = x1 - x0 + 1, h = y1 - y0 + 1, dh = px, dw = MAX(1, px * w / h);
    if (dw > maxw) { dw = maxw; dh = MAX(1, maxw * h / w); }
    pixman_image_t *sub = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h, d + y0 * B + x0, B * 4);
    img = scaled(sub, w, h, dw, dh);
    pixman_image_unref(sub);
    if (img && strstr(name, "-symbolic")) image_tint(img);
  }
  pixman_image_unref(big);
  return img;
}

pixman_image_t *icon_from_memory(const uint8_t *buf, size_t len, int px) {
  if (!buf || !len) return NULL;
  pixman_image_t *j = jpeg_icon(NULL, buf, len, px);
  return j ? j : png_icon(NULL, buf, len, px);
}
