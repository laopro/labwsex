/* system/one_shot.c: buffer de imagen que se usa una vez y se suelta */
#include "system/system.h"

/* ---------- fondo ----------
 * Color: buffer de 1x1 estirado (casi 0 memoria). Imagen: se decodifica, se escala y el
 * buffer se libera en cuanto el compositor lo suelta. La imagen va en 16 bits con tramado: se ve
 * practicamente igual y la textura que guarda el compositor ocupa la mitad. Los clics pasan a labwc. */
typedef struct { void *data; size_t size; } Shm;
void hold_released(void *p, struct wl_buffer *b) {
  Shm *s = p;
  munmap(s->data, s->size);
  free(s);
  wl_buffer_destroy(b);
}
static const struct wl_buffer_listener REL = {hold_released};
struct wl_buffer *one_shot(int w, int h, bool half, uint32_t **px) {
  if (w <= 0 || h <= 0 || (int64_t)w * h > 67108864) return NULL;
  int stride = half ? (w * 2 + 3) & ~3 : w * 4;
  void *data;
  struct wl_buffer *b = shm_buffer(w, h, stride, half ? WL_SHM_FORMAT_RGB565 : WL_SHM_FORMAT_XRGB8888, &data);
  if (!b) return NULL;
  Shm *s = malloc(sizeof *s);
  s->data = data; s->size = (size_t)stride * h;
  wl_buffer_add_listener(b, &REL, s);
  *px = data;
  return b;
}
