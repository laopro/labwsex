/* bar/network.c: icono y texto de la red */
#include "bar/bar.h"

struct NetState net = {.pct = -2};

/* interfaz de la ruta por defecto; IPv6 solo si no hay IPv4 */
static void route_iface(char *out, size_t n) {
  char line[256], ifn[32], dst[40];
  unsigned dest, gw, flags;
  for (int v6 = 0; v6 < 2 && !*out; v6++) {
    FILE *f = fopen(v6 ? "/proc/net/ipv6_route" : "/proc/net/route", "re");
    while (f && !*out && fgets(line, sizeof line, f))
      if (v6 ? sscanf(line, "%39s %x %*s %*s %*s %*s %*s %*s %*s %31s", dst, &dest, ifn) == 3 && !dest && strcmp(ifn, "lo") && strspn(dst, "0") == 32
             : sscanf(line, "%31s %x %x %x", ifn, &dest, &gw, &flags) == 4 && !dest && (flags & 1)) snprintf(out, n, "%s", ifn);
    if (f) fclose(f);
  }
}
static int wifi_signal(const char *iface) { /* 0..100, -1 si no se sabe */
  char line[256];
  int pct = -1;
  FILE *f = fopen("/proc/net/wireless", "re");
  while (f && fgets(line, sizeof line, f)) {
    char *c = strchr(line, ':');
    float link, level;
    if (!c) continue;
    *c = 0;
    if (!strcmp(line + strspn(line, " "), iface) && sscanf(c + 1, "%*x %f %f", &link, &level) == 2)
      pct = CLAMP((int)(level < 0 ? (level + 90) * 100 / 45 : link * 100 / 70), 0, 100);
  }
  if (f) fclose(f);
  return pct;
}
void bar_refresh_net(void) {
  char iface[32] = "", p[128];
  route_iface(iface, sizeof iface);
  snprintf(p, sizeof p, "/sys/class/net/%s/wireless", iface);
  int kind = !*iface ? NET_OFF : access(p, F_OK) ? NET_WIRED : NET_WIFI, pct = kind == NET_WIFI ? wifi_signal(iface) : -1;
  if (kind == net.kind && pct == net.pct) return;
  net.kind = kind; net.pct = pct;
  const char *q = pct < 0 ? "good" : pct >= 75 ? "excellent" : pct >= 50 ? "good" : pct >= 25 ? "ok" : pct > 5 ? "weak" : "none";
  if (kind == NET_WIFI) snprintf(net.icon[0], sizeof net.icon[0], "network-wireless-signal-%s", q);
  else snprintf(net.icon[0], sizeof net.icon[0], kind == NET_OFF ? "network-offline" : "network-wired");
  snprintf(net.icon[1], sizeof net.icon[1], "%.38s-symbolic", net.icon[0]);
  bar_dirty_all();
}
void net_tip(char *out, size_t n) { /* globo: el nombre de la red (el Wi-Fi) y si hay conexion */
  char *id = NULL, *path = NULL;
  sd_bus_message *m = NULL;
  if (net.kind == NET_OFF) { snprintf(out, n, "Not connected\nNo connections are available"); return; }
  if (G.sys && BUS_WAIT(G.sys, sd_bus_get_property(b_, NMS, "/org/freedesktop/NetworkManager", NMS, "PrimaryConnection", NULL, &m, "o")) >= 0) {
    const char *o;
    if (sd_bus_message_read(m, "o", &o) > 0 && strcmp(o, "/")) path = strdup(o);
  }
  sd_bus_message_unref(m);
  if (path) sd_bus_get_property_string(G.sys, NMS, path, NMS ".Connection.Active", "Id", NULL, &id);
  snprintf(out, n, "%s\nInternet access", id ? id : net.kind == NET_WIRED ? "Network" : "Wi-Fi");
  free(id); free(path);
}
