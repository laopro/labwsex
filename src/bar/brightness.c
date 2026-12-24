/* bar/brightness.c: subir o bajar el brillo un paso (teclas y rueda sobre la bateria) */
#include "bar/bar.h"

int brightness_step(int dir) {
  char dev[64];
  long max, cur = backlight_get(dev, sizeof dev, &max);
  if (cur < 0) return -1;
  long v = CLAMP(cur + dir * MAX(1, max * 5 / 100), 1, max);
  backlight_set(dev, v);
  return (int)((v * 100 + max / 2) / max);
}
