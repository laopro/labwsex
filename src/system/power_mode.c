/* system/power_mode.c: modo de energia (power-profiles-daemon): uno con bateria y otro enchufada, y se vuelve solo al de cada caso */
#include "system/system.h"

#define PP "org.freedesktop.UPower.PowerProfiles"
#define PP_PATH "/org/freedesktop/UPower/PowerProfiles"
static int refresh(sd_bus_message *m, void *u, sd_bus_error *e) { pane_power_changed(); return 0; }
void power_mode_apply(void) { /* "keep": no se ha elegido, se queda el que haya. Con el ahorro puesto manda el ahorro */
  const char *m = on_battery() ? S.mode_bat : S.mode_plug;
  if (G.sys && !battery_saver() && *m && strcmp(m, "keep")) bus_set(PP, PP_PATH, PP, "ActiveProfile", refresh, "s", m);
}
void power_mode_choose(const char *mode, const char *was) { /* was: el que habia, que pasa a ser el del otro caso si aun no tiene */
  bool b = on_battery();
  bool keep = !strcmp(b ? S.mode_plug : S.mode_bat, "keep"), same = !strcmp(b ? S.mode_bat : S.mode_plug, mode);
  battery_saver_set(false); /* como la barra deslizante de Windows 10: elegir un modo quita el ahorro */
  settings_set("power", b ? "mode_battery" : "mode_plugged", mode);
  if (same) power_mode_apply(); /* lo cambio otro programa: guardar lo mismo no lo pone */
  if (was && keep) settings_set("power", b ? "mode_plugged" : "mode_battery", was);
}
