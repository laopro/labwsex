/* bar/network.c: icono y texto de la red */
#include "bar/bar.h"

char net_text[32], net_icon[2][48]; /* iconos [2]: el de panel del tema y, si no existe, el simbolico */

void bar_refresh_net(void) {
  char iface[32] = "", s[32];
  FILE *f = fopen("/proc/net/route", "re");
  char line[256];
  while (f && fgets(line, sizeof line, f)) {
    char ifn[32];
    unsigned dest, gw, flags;
    if (sscanf(line, "%31s %x %x %x", ifn, &dest, &gw, &flags) == 4 && dest == 0 && (flags & 1)) { snprintf(iface, sizeof iface, "%s", ifn); break; }
  }
  if (f) fclose(f);
  if (!*iface) { /* sin ruta IPv4: probar IPv6 */
    f = fopen("/proc/net/ipv6_route", "re");
    while (f && fgets(line, sizeof line, f)) {
      char dst[40], ifn[32];
      int plen;
      if (sscanf(line, "%39s %x %*s %*s %*s %*s %*s %*s %*s %31s", dst, &plen, ifn) == 3 && plen == 0 && strcmp(ifn, "lo") &&
          !strcmp(dst, "00000000000000000000000000000000")) { snprintf(iface, sizeof iface, "%s", ifn); break; }
    }
    if (f) fclose(f);
  }
  if (!*iface) snprintf(s, sizeof s, "Offline");
  else {
    char p[128];
    snprintf(p, sizeof p, "/sys/class/net/%s/wireless", iface);
    if (access(p, F_OK)) snprintf(s, sizeof s, "Wired");
    else {
      int pct = -1;
      f = fopen("/proc/net/wireless", "re");
      while (f && fgets(line, sizeof line, f)) {
        char *c = strchr(line, ':');
        if (!c) continue;
        *c = 0;
        char *n = line;
        while (*n == ' ') n++;
        if (strcmp(n, iface)) continue;
        float link, level;
        if (sscanf(c + 1, "%*x %f %f", &link, &level) == 2) pct = level < 0 ? CLAMP((int)((level + 90) * 100 / 45), 0, 100) : CLAMP((int)(link * 100 / 70), 0, 100);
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
    if (base) { snprintf(net_icon[0], sizeof net_icon[0], "%s", base); snprintf(net_icon[1], sizeof net_icon[1], "%s-symbolic", base); }
    else { snprintf(net_icon[0], sizeof net_icon[0], "network-wireless-signal-%s", q); snprintf(net_icon[1], sizeof net_icon[1], "network-wireless-signal-%s-symbolic", q); }
    bar_dirty_all();
  }
}
