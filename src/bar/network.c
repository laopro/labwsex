/* bar/network.c: icono y texto de la red */
#include "bar/bar.h"

char net_text[32], net_icon[2][48]; /* iconos [2]: el de panel del tema y, si no existe, el simbolico */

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
void bar_refresh_net(void) {
  char iface[32] = "", s[32], line[256];
  route_iface(iface, sizeof iface);
  if (!*iface) snprintf(s, sizeof s, "Offline");
  else {
    char p[128];
    snprintf(p, sizeof p, "/sys/class/net/%s/wireless", iface);
    if (access(p, F_OK)) snprintf(s, sizeof s, "Wired");
    else {
      int pct = -1;
      FILE *f = fopen("/proc/net/wireless", "re");
      while (f && fgets(line, sizeof line, f)) {
        char *c = strchr(line, ':');
        if (!c) continue;
        *c = 0;
        char *n = line;
        while (*n == ' ') n++;
        if (strcmp(n, iface)) continue;
        float link, level;
        if (sscanf(c + 1, "%*x %f %f", &link, &level) == 2)
          pct = level < 0 ? CLAMP((int)((level + 90) * 100 / 45), 0, 100) : CLAMP((int)(link * 100 / 70), 0, 100);
      }
      if (f) fclose(f);
      if (pct >= 0) snprintf(s, sizeof s, "Wifi %d%%", pct); else snprintf(s, sizeof s, "Wifi");
    }
  }
  if (strcmp(s, net_text)) {
    snprintf(net_text, sizeof net_text, "%s", s);
    int pct = !strncmp(s, "Wifi ", 5) ? atoi(s + 5) : -1;
    const char *q = pct < 0 ? "good" : pct >= 75 ? "excellent" : pct >= 50 ? "good" : pct >= 25 ? "ok" : pct > 5 ? "weak" : "none";
    const char *base = !strcmp(s, "Offline") ? "network-offline" : !strcmp(s, "Wired") ? "network-wired" : NULL;
    if (base) snprintf(net_icon[0], sizeof net_icon[0], "%s", base);
    else snprintf(net_icon[0], sizeof net_icon[0], "network-wireless-signal-%s", q);
    snprintf(net_icon[1], sizeof net_icon[1], "%.38s-symbolic", net_icon[0]);
    bar_dirty_all();
  }
}
