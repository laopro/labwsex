/* pane/wifi.c: panel de Wi-Fi (NetworkManager): redes, contrasena y conectar */
#include "pane/pane.h"

static void wifi_scan(bool fresh);

static bool wifi_on;
char *wifi_known;    /* "nmcli connection show": solo al desplegar una red (para Olvidar / reconectar) */
Net *wifi_nets;          /* redes visibles, sin repetir, la conectada primero y luego por senal */
int wifi_nnets;
uintptr_t wifi_epoch;
static bool wifi_ready, wifi_available, wifi_rescan;

static void wifi_listed(const char *out, int status, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  char *copy = strdup(out), *p = copy, *line;
  Net *next = calloc(40, sizeof *next);
  if (!next || !copy) { free(next); free(copy); return; }
  free(wifi_nets);
  wifi_nets = next;
  wifi_nnets = 0;
  while ((line = strsep(&p, "\n"))) {
    /* SSID is last so even colons and backslashes in its name survive. */
    char *used = strsep(&line, ":"), *signal = strsep(&line, ":"), *security = strsep(&line, ":");
    if (!line || !*line || strlen(line) >= sizeof next->ssid) continue;
    const char *ssid = line;
    bool use = *used == '*';
    int strength = atoi(signal);
    int j;
    for (j = 0; j < wifi_nnets && strcmp(wifi_nets[j].ssid, ssid); j++);
    if (j == wifi_nnets) { if (wifi_nnets == 40) continue; snprintf(wifi_nets[wifi_nnets++].ssid, sizeof wifi_nets->ssid, "%s", ssid); }
    if (use || strength > wifi_nets[j].signal) wifi_nets[j].signal = strength;
    wifi_nets[j].use |= use;
    wifi_nets[j].secured |= *security && strcmp(security, "--");
  }
  free(copy);
  for (int i = 0; i < wifi_nnets; i++) /* en uso primero, luego por senal */
    for (int j = i + 1; j < wifi_nnets; j++)
      if (wifi_nets[j].use > wifi_nets[i].use || (wifi_nets[j].use == wifi_nets[i].use && wifi_nets[j].signal > wifi_nets[i].signal)) { Net t = wifi_nets[i]; wifi_nets[i] = wifi_nets[j]; wifi_nets[j] = t; }
  pane_rebuild();
  if (wifi_rescan) { wifi_rescan = false; wifi_scan(true); }
}
static void wifi_scan(bool fresh) {
  const char *v[] = {"env", "LC_ALL=C", "nmcli", "-t", "--escape", "no", "-f", "IN-USE,SIGNAL,SECURITY,SSID",
                     "device", "wifi", "list", "--rescan", fresh ? "yes" : "no", NULL};
  capture(v, wifi_listed, (void *)wifi_epoch);
}
static void wifi_saved(const char *out, int st, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  free(wifi_known);
  wifi_known = strdup(out);
  pane_rebuild();
}
static bool is_known(const char *ssid) {
  char want[128];
  snprintf(want, sizeof want, "802-11-wireless:%s\n", ssid);
  return wifi_known && strstr(wifi_known, want);
}
static void wifi_state(const char *out, int st, void *token) {
  if ((uintptr_t)token != wifi_epoch || !P.open || P.kind != PANE_NET) return;
  wifi_ready = true;
  wifi_available = !strncmp(out,"enabled",7) || !strncmp(out,"disabled",8);
  wifi_on = !strncmp(out,"enabled",7);
  if (wifi_on) {
    const char *k[] = {"env", "LC_ALL=C", "nmcli", "--escape", "no", "-t", "-f", "TYPE,NAME", "connection", "show", NULL};
    capture(k, wifi_saved, token);
    wifi_scan(false);
  }
  pane_rebuild();
}
void wifi_query(bool fresh) {
  if (!P.open || P.kind != PANE_NET) return;
  wifi_epoch++;
  wifi_ready = false;
  wifi_rescan = fresh;
  const char *v[] = {"env", "LC_ALL=C", "nmcli", "-t", "radio", "wifi", NULL};
  capture(v, wifi_state, (void *)wifi_epoch);
}
void wifi_rows(void) {
  if (!wifi_ready || !wifi_available) {
    row_add(R_TEXT, 0, wifi_ready ? "NetworkManager unavailable" : "Loading Wi-Fi…", NULL);
    row_add(R_LINK, 900, "Network & Internet settings", NULL);
    return;
  }
  row_add(R_TOGGLE, 1, "Wi-Fi", NULL)->on = wifi_on;
  if (P.status[0]) row_add(R_TEXT, 0, P.status, NULL);
  row_add(R_SEP, 0, NULL, NULL);
  if (!wifi_on) { row_add(R_TEXT, 0, "Wi-Fi is turned off", NULL); row_add(R_LINK, 900, "Network & Internet settings", NULL); return; }
  Net *nets = wifi_nets;
  int n = wifi_nnets;
  for (int i = 0; i < n; i++) {
    bool open_ = P.sel[0] && !strcmp(P.sel, nets[i].ssid), k = open_ && is_known(nets[i].ssid);
    const char *lvl = nets[i].signal > 75 ? "excellent" : nets[i].signal > 50 ? "good" : nets[i].signal > 25 ? "ok" : "weak";
    const char *sub = nets[i].use ? (nets[i].secured ? "Connected, secured" : "Connected") : nets[i].secured ? "Secured" : "Open";
    Row *r = row_add(R_ITEM, 100 + i, nets[i].ssid, sub);
    r->on = nets[i].use || open_;
    r->val = nets[i].use | k << 1 | nets[i].secured << 2;
    snprintf(r->icon, sizeof r->icon, "network-wireless-signal-%s-symbolic", lvl);
    snprintf(r->data, sizeof r->data, "%s", nets[i].ssid);
    if (!open_) continue;
    /* desplegada como en Windows 10: botones a la derecha, o la clave si hace falta */
    if (P.asking[0] && !strcmp(P.asking, nets[i].ssid)) {
      row_add(R_TEXT, 0, "Enter the network security key", NULL);
      Row *e = row_add(R_ENTRY, 3, NULL, NULL);
      snprintf(e->data, sizeof e->data, "%s", nets[i].ssid);
      continue;
    }
    Row *b = row_add(R_BTNS, 6, nets[i].use ? "Disconnect" : "Connect", k ? "Forget" : NULL);
    b->val = r->val;
    snprintf(b->data, sizeof b->data, "%s", nets[i].ssid);
  }
  if (!n) row_add(R_TEXT, 0, "No networks", NULL);
  row_add(R_LINK, 900, "Network & Internet settings", NULL); /* como Windows 10: al final, la pagina de Configuracion */
}
static void wifi_after(const char *out, int st, void *u) {
  if (!P.open || P.kind != PANE_NET) return;
  free(wifi_known); wifi_known = NULL; /* pudo cambiar (olvidar, conectar a una nueva) */
  wifi_query(false);
  after_cmd(out, st, u);
}
static void wifi_cmd_refresh(const char *const argv[], const char *busy, const char *ok) {
  pane_say(busy);
  capture(argv, wifi_after, (void *)ok);
}
void wifi_kb_off(void) { /* el teclado vuelve a la app (solo se toma para escribir la clave) */
  if (!P.kb) return;
  P.kb = false;
  if (P.bar && P.bar->ls) {
    zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    wl_surface_commit(P.bar->s);
  }
  kb_acquire(); /* Esc sigue cerrando el panel */
}
void wifi_send(void) {
  if (!P.asking[0]) return;
  const char *a[] = {"nmcli", "device", "wifi", "connect", P.asking, "password", P.pw, NULL};
  wifi_cmd_refresh(a, "Connecting...", "Connected");
  P.asking[0] = 0;
  explicit_bzero(P.pw, sizeof P.pw);
  wifi_kb_off();
}
static void wifi_ask(const char *ssid) {
  snprintf(P.asking, sizeof P.asking, "%s", ssid);
  P.pw[0] = 0;
  P.show_pw = false;
  if (!P.kb && P.bar && P.bar->ls) { /* la barra toma el teclado solo mientras se escribe */
    zwlr_layer_surface_v1_set_keyboard_interactivity(P.bar->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(P.bar->s);
    kb_acquire();
    P.kb = true;
  }
  pane_rebuild();
}
void wifi_act(Row *r, int part) {
  if (r->id == 900) { pane_close(); open_settings("Network"); return; }
  if (r->id == 1 && G.sys) { /* encender/apagar por D-Bus, sin nmcli */
    r->on = !r->on;
    surf_dirty(&P.surf);
    sd_bus_call_method_async(G.sys, NULL, NM, "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties", "Set", wifi_set_done, NULL,
                             "ssv", NM, "WirelessEnabled", "b", (int)r->on);
  } else if (r->id == 3) {
    if (part == 1) wifi_send();
    else if (part == 2) { P.show_pw = !P.show_pw; pane_rebuild(); }
  } else if (r->id == 6) {
    int f = r->val;
    if (part == 2) {
      const char *a[] = {"nmcli", "connection", "delete", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Forgetting...", "Network forgotten");
    } else if (f & 1) {
      const char *a[] = {"nmcli", "connection", "down", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Disconnecting...", "Disconnected");
    } else if (f & 2) {
      const char *a[] = {"nmcli", "connection", "up", "id", r->data, NULL};
      wifi_cmd_refresh(a, "Connecting...", "Connected");
    } else if (f & 4) wifi_ask(r->data);
    else {
      const char *a[] = {"nmcli", "device", "wifi", "connect", r->data, NULL};
      wifi_cmd_refresh(a, "Connecting...", "Connected");
    }
  } else if (r->id >= 100) { /* clic en una red: se despliega (otro clic la pliega) */
    bool same = P.sel[0] && !strcmp(P.sel, r->data);
    snprintf(P.sel, sizeof P.sel, "%s", same ? "" : r->data);
    if (P.asking[0] && strcmp(P.asking, P.sel)) { P.asking[0] = 0; explicit_bzero(P.pw, sizeof P.pw); wifi_kb_off(); }
    pane_rebuild();
  }
}
