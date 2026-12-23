/* system/screens_power.c: apagar y prender las pantallas */
#include "system/system.h"
#include "wlr-output-power.h"

/* apagar las pantallas sin uso (lo que mas gasta en una laptop); se prenden al mover el raton o una tecla */
static struct zwlr_output_power_manager_v1 *opm;
static struct zwlr_output_power_v1 *opw[8];
static int nopw, lit; /* lit: las que faltan de apagarse */
static void op_failed(void *d, struct zwlr_output_power_v1 *p) { if (lit && !--lit) screens_dark(); }
static void op_mode(void *d, struct zwlr_output_power_v1 *p, uint32_t m) { if (m == ZWLR_OUTPUT_POWER_V1_MODE_OFF) op_failed(d, p); }
static const struct zwlr_output_power_v1_listener OP_EV = {op_mode, op_failed};
void screens_power(bool on) {
  if (!on) {
    if (opm || !G.opm_name || !G.reg) { if (!lit) screens_dark(); return; }
    opm = wl_registry_bind(G.reg, G.opm_name, &zwlr_output_power_manager_v1_interface, 1);
    Output *o;
    wl_list_for_each(o, &G.outputs, link) {
      if (nopw >= 8) break;
      opw[nopw] = zwlr_output_power_manager_v1_get_output_power(opm, o->wl);
      zwlr_output_power_v1_add_listener(opw[nopw], &OP_EV, NULL);
      zwlr_output_power_v1_set_mode(opw[nopw], ZWLR_OUTPUT_POWER_V1_MODE_OFF);
      nopw++;
    }
    lit = nopw;
    if (!lit) screens_dark();
  } else {
    if (!opm) return;
    int n = nopw;
    nopw = lit = 0;
    tick_now(); /* la hora de ahora antes de prender: si no, se ve un momento la de cuando se apago */
    surfs_render();
    for (int i = 0; i < n; i++) {
      zwlr_output_power_v1_set_mode(opw[i], ZWLR_OUTPUT_POWER_V1_MODE_ON);
      zwlr_output_power_v1_destroy(opw[i]);
    }
    zwlr_output_power_manager_v1_destroy(opm);
    opm = NULL;
  }
  if (!on) { preview_reset(); tick_now(); }
  bar_meters_changed();
  wl_display_flush(G.dpy);
}
bool screens_off(void) { return nopw > 0; }
