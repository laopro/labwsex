/* bar/bar.c: crear, quitar y refrescar la barra; reloj; atajos Win+N y abrir paneles; cambios de bateria y red (netlink); margen de rc.xml */
#include "bar/bar.h"
#include <linux/netlink.h>
#include <linux/rtnetlink.h>

char clock_text[64];
bool bar_needs_seconds(void) { return nlayouts > 1 && S.show_layout && !layout_told; }
void bar_tick(void) {
  time_t t = time(NULL);
  char s[64];
  const char *fmt = S.clock24 ? (S.show_date ? "%H:%M  %d/%m/%Y" : "%H:%M") : (S.show_date ? "%-I:%M %p  %d/%m/%Y" : "%-I:%M %p");
  strftime(s, sizeof s, fmt, localtime(&t));
  if (strcmp(s, clock_text)) { snprintf(clock_text, sizeof clock_text, "%s", s); bar_dirty_all(); pane_tick(); }
  refresh_layout();
  static time_t last;
  static time_t last_vol;
  if (t - last >= 60 || t < last) { last = t - t % 60; bar_refresh_battery(); bar_refresh_net(); }
  /* el volumen se lee al momento con las teclas y el panel; esto solo atrapa cambios hechos desde fuera */
  if (t - last_vol >= 300 || t < last_vol) { last_vol = t; bar_refresh_volume(); }
}

/* cambios de red (rtnetlink) y de bateria/cargador (uevent): se actualiza al momento */
static sd_event_source *debounce;
static int debounced(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(debounce);
  debounce = NULL;
  bar_refresh_net();
  bar_refresh_battery();
  return 0;
}
static int on_netlink(sd_event_source *s, int fd, uint32_t ev, void *u) {
  char b[8192] __attribute__((aligned(4)));
  bool hit = false;
  ssize_t k;
  while ((k = recv(fd, b, sizeof b, MSG_DONTWAIT)) > 0) {
    if (u) { hit |= memmem(b, k, "SUBSYSTEM=power_supply", 22) != NULL; continue; }
    /* el Wi-Fi avisa a cada rato (busquedas, senal) sin que la conexion cambie: eso se ignora */
    int len = k;
    for (struct nlmsghdr *h = (struct nlmsghdr *)b; NLMSG_OK(h, len); h = NLMSG_NEXT(h, len))
      hit |= h->nlmsg_type != RTM_NEWLINK || ((struct ifinfomsg *)NLMSG_DATA(h))->ifi_change != 0;
  }
  if (hit && !debounce) debounce = timer_after(700, debounced, NULL);
  return 0;
}
static void watch_netlink(int proto, uint32_t groups, void *tag) {
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, proto);
  struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = groups};
  if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a)) { if (fd >= 0) close(fd); return; }
  sd_event_add_io(G.ev, NULL, fd, EPOLLIN, on_netlink, tag);
}
void tasks_init(void) {
  wl_list_init(&wins);
  last_min = NULL;
  bt_watch();
  if (G.sys) sd_bus_match_signal(G.sys, NULL, NMS, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "PropertiesChanged", wifi_changed, NULL);
  timer_after(2000, session_restore, NULL); /* BlueZ y NetworkManager ya respondieron */
  if (G.ftm) zwlr_foreign_toplevel_manager_v1_add_listener(G.ftm, &FTM_EV, NULL);
  layouts_load();
  const char *opt = getenv("XKB_DEFAULT_OPTIONS");
  char *p_rc = path_join(G.cfg, "rc.xml"), *rc = read_file(p_rc, NULL);
  layout_told = opt && strstr(opt, "grp:win_space_toggle") && rc && strstr(rc, "labwc-msg layout");
  free(rc);
  free(p_rc);
  DIR *d = opendir("/sys/class/leds");
  struct dirent *e;
  while (d && (e = readdir(d)) && nleds < 8)
    if (strstr(e->d_name, "::scrolllock")) {
      char p[300];
      snprintf(p, sizeof p, "/sys/class/leds/%s/brightness", e->d_name);
      led_paths[nleds++] = strdup(p);
    }
  if (d) closedir(d);
  watch_netlink(NETLINK_ROUTE, RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE, NULL);
  watch_netlink(NETLINK_KOBJECT_UEVENT, 1, (void *)1);
  pins_load();
  bar_meters_changed();
}

/* El espacio de la barra lo aparta labwc con un <margin> fijo que "apply" escribe en rc.xml: asi, si la barra se reinicia
 * o falla, las ventanas maximizadas ni se enteran (antes crecian y volvian, y las lentas se quedaban debajo de la barra).
 * Si no hay margen para esta pantalla, lo aparta la barra misma como siempre. */
static bool margin_fixed(Output *o) {
  char *p = path_join(G.cfg, "rc.xml"), line[512], want[64], out[64];
  FILE *f = fopen(p, "re");
  free(p);
  if (!f) return false;
  snprintf(want, sizeof want, " %s=\"%d\"", S.bar_top ? "top" : "bottom", BAR_H);
  snprintf(out, sizeof out, " output=\"%s\"", o->conn);
  bool ok = false;
  while (!ok && fgets(line, sizeof line, f))
    ok = strstr(line, "<!-- labwsex bar -->") && strstr(line, want) && (!strstr(line, " output=") || strstr(line, out));
  fclose(f);
  return ok;
}
void bar_create(Output *o) {
  Surf *f = &o->bar;
  f->paint = bar_paint;
  f->motion = bar_motion;
  f->leave = bar_leave;
  f->press = bar_press;
  f->release = bar_release;
  f->scroll = bar_scroll;
  f->closed = bar_closed;
  f->data = calloc(1, sizeof(BarData));
  surf_layer(f, o, ZWLR_LAYER_SHELL_V1_LAYER_TOP,
             (S.bar_top ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
             0, BAR_H, margin_fixed(o) ? -1 : BAR_H, "panel");
  o->bar_up = false;
  bar_set_layer();
}
/* barra en todas las pantallas o solo en la principal (la de la laptop; si no hay, la primera) */
static Output *main_output(void) {
  Output *o, *first = NULL;
  wl_list_for_each(o, &G.outputs, link) {
    if (!strncmp(o->conn, "eDP", 3) || !strncmp(o->conn, "LVDS", 4) || !strncmp(o->conn, "DSI", 3)) return o;
    if (!first) first = o;
  }
  return first;
}
void bars_sync(void) {
  Output *m = S.bar_all ? NULL : main_output(), *o;
  wl_list_for_each(o, &G.outputs, link) {
    bool want = !m || o == m;
    if (want && !o->bar.s) bar_create(o);
    else if (!want && o->bar.s) {
      menu_close(); pane_close(); launcher_close(); snip_close();
      bar_destroy(o);
    }
  }
}
void bars_rebuild(void) {
  menu_close();
  task_drag.w = NULL;
  Output *o;
  wl_list_for_each(o, &G.outputs, link) if (o->bar.s) { bar_destroy(o); bar_create(o); }
}
void bar_destroy(Output *o) {
  if (group_hover.bar == &o->bar) { group_hover_cancel(); group_hover.bar = NULL; group_hover.w = NULL; }
  preview_close();
  if (tooltip.out == o) tooltip_hide();
  if (menu_st.open && menu_st.top.surf.out == o) menu_close();
  surf_destroy(&o->bar);
  free(o->bar.data);
  o->bar.data = NULL;
}

/* ---------- atajos (core/commands.c) ---------- */
/* donde se trabaja: la pantalla de lo nuestro que esta bajo el puntero (la barra), o la de la ventana activa */
static Output *current_bar(void) {
  Output *o, *first = NULL;
  struct wl_output *at = G.focus && G.focus->out ? G.focus->out->wl : NULL;
  Win *w;
  if (!at) wl_list_for_each(w, &wins, link) if (w->active) at = w->out;
  wl_list_for_each(o, &G.outputs, link) {
    if (!o->bar.ls) continue;
    if (o->wl == at) return o;
    if (!first) first = o;
  }
  return first;
}
void bar_task_key(int k) { /* Win+1..9: el k-esimo boton (desde 0), anclados incluidos */
  popups_close();
  Slot sl[64];
  if (k < 0 || k >= task_slots(sl, 64)) return;
  Win *w = sl[k].w;
  if (!w) pin_launch(sl[k].pin);
  else if (w->active && !w->min) zwlr_foreign_toplevel_handle_v1_set_minimized(w->h);
  else win_activate(w);
}
/* panel que abre cada boton, y su nombre en "labwc-msg pane NOMBRE" */
static const struct { char name[6]; int8_t button, pane; } PANES[] = {
    {"bat", K_BAT, PANE_BAT}, {"net", K_NET, PANE_NET}, {"bt", K_BT, PANE_BT}, {"vol", K_VOL, PANE_VOL}, {"notif", K_NOTIF, PANE_NOTIF},
    {"cal", K_CLOCK, PANE_CAL}, {"proj", -1, PANE_PROJ}, {"lang", K_LAYOUT, PANE_LANG}, {"tray", K_TRAYBOX, 0}};
int bar_button_pane(int kind) {
  for (size_t i = 0; i < sizeof PANES / sizeof *PANES; i++) if (PANES[i].button == kind) return PANES[i].pane;
  return 0;
}
void bar_pane_key(const char *name) { /* abre un panel pegado a su boton; oculto, a la derecha */
  Output *o = current_bar();
  if (!o) return;
  BarData *b = o->bar.data;
  for (size_t i = 0; i < sizeof PANES / sizeof *PANES; i++) {
    if (strcmp(name, PANES[i].name)) continue;
    int x = o->bar.w - 40, w = 40;
    bool found = false;
    for (int k = 0; b && k < b->n && !found; k++)
      if (b->hit[k].kind == PANES[i].button) { x = b->hit[k].x; w = b->hit[k].w; found = true; }
    if (PANES[i].pane) pane_toggle(PANES[i].pane, &o->bar);
    else if (found) tray_box(&o->bar, x, w); /* la cajita de iconos ocultos (la flechita ^) */
    return;
  }
}
