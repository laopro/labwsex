/* bar/meters.c: barritas de RAM, CPU, red, temperatura y GHz: lectura de /proc y /sys */
#include "bar/bar.h"

int meter_v[NM]; /* 0..100 */
char meter_tip[NM][64], meter_val[NM][16]; /* meter_val: el numero que se ve (temperatura, GHz) */ /* el valor exacto, para el globo al pasar el raton */
static sd_event_source *meter_t;

static unsigned long long cpu_busy, cpu_all, net_bytes;
static uint64_t net_ms;
static unsigned long long read_ull(const char *s, const char *key) {
  const char *p = strstr(s, key);
  return p ? strtoull(p + strlen(key), NULL, 10) : 0;
}
/* los archivos de /proc quedan abiertos mientras haya barritas: cada lectura es un solo pread */
static int meter_fd[3] = {-1, -1, -1};
static const char *const METER_FILE[3] = {"/proc/meminfo", "/proc/stat", "/proc/net/dev"};
static int meter_read(int i, char *buf, size_t cap) {
  if (meter_fd[i] < 0) meter_fd[i] = open(METER_FILE[i], O_RDONLY | O_CLOEXEC);
  ssize_t n = meter_fd[i] < 0 ? -1 : pread(meter_fd[i], buf, cap - 1, 0);
  if (n < 0) return 0;
  buf[n] = 0;
  return 1;
}
/* temperatura del procesador: el sensor del paquete (coretemp, k10temp...); si no hay, el de ACPI */
static int temp_fd = -1;
static void temp_open(void) {
  static const char *const want[] = {"coretemp", "k10temp", "zenpower", "cpu_thermal", "soc_thermal", "acpitz"};
  int best = 99;
  char p[96], nm[32];
  for (int h = 0; h < 32; h++) {
    snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", h);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    ssize_t n = read(fd, nm, sizeof nm - 1);
    close(fd);
    if (n <= 0) continue;
    nm[n] = 0; nm[strcspn(nm, "\n")] = 0;
    for (int k = 0; k < best && k < 6; k++)
      if (!strcmp(nm, want[k])) {
        snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/temp1_input", h);
        int f = open(p, O_RDONLY | O_CLOEXEC);
        if (f >= 0) { if (temp_fd >= 0) close(temp_fd); temp_fd = f; best = k; }
        break;
      }
  }
}
/* GHz: el nucleo mas rapido ahora (como "Velocidad" en Windows), contra el maximo del procesador */
static int *freq_fd, freq_n;
static long freq_max;
static void freq_open(void) {
  long n = sysconf(_SC_NPROCESSORS_CONF);
  freq_fd = calloc(MAX(n, 1), sizeof *freq_fd);
  if (!freq_fd) return;
  char p[80], b[32];
  for (long i = 0; i < n; i++) {
    snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%ld/cpufreq/scaling_cur_freq", i);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) freq_fd[freq_n++] = fd;
  }
  int fd = open("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", O_RDONLY | O_CLOEXEC);
  ssize_t r = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
  if (fd >= 0) close(fd);
  freq_max = r > 0 ? (b[r] = 0, atol(b)) : 0;
}
static void hw_close(void) {
  if (!S.meter[3] && temp_fd >= 0) { close(temp_fd); temp_fd = -1; }
  if (!S.meter[4] && freq_fd) { for (int i = 0; i < freq_n; i++) close(freq_fd[i]); free(freq_fd); freq_fd = NULL; freq_n = 0; }
}
static long read_long(int fd) {
  char b[32];
  ssize_t n = pread(fd, b, sizeof b - 1, 0);
  return n > 0 ? (b[n] = 0, atol(b)) : -1;
}
static void meters_dirty(void) { /* solo el pedazo de la barra donde estan los medidores (su ancho no cambia) */
  Output *o;
  wl_list_for_each(o, &G.outputs, link) {
    BarData *b = o->bar.data;
    bool any = false;
    for (int i = 0; b && i < b->n; i++) {
      Hit *t = &b->hit[i];
      if (t->kind == K_SYS || t->kind == K_TEMP || t->kind == K_FREQ) { surf_dirty_rect(&o->bar, t->x, 0, t->w, BAR_H); any = true; }
    }
    if (!any) surf_dirty(&o->bar);
  }
}
static void meter_sample(void) {
  char buf[8192];
  int v[NM] = {0, 0, 0, meter_v[3], meter_v[4]};
  bool vdirty = false;
  static unsigned turn;
  bool slow = turn++ % 2 == 0; /* temperatura y GHz cambian despacio: una de cada dos vueltas */
  if (S.meter[3] && (slow || !meter_val[3][0])) {
    if (temp_fd < 0) temp_open();
    long mc = temp_fd >= 0 ? read_long(temp_fd) : -1;
    if (mc > 0) {
      int c = (int)((mc + 500) / 1000);
      v[3] = CLAMP((c - 30) * 100 / 70, 0, 100); /* 30 °C vacia, 100 °C llena */
      int old = atoi(meter_val[3]);
      if (!meter_val[3][0] || abs(c - old) >= 2) { snprintf(meter_val[3], sizeof meter_val[3], "%d°C", c); vdirty = true; } /* 1 °C de vaiven no se repinta */
      snprintf(meter_tip[3], sizeof meter_tip[3], "Processor temperature: %d °C", c);
    }
  }
  if (S.meter[4] && (slow || !meter_val[4][0])) {
    if (!freq_fd) freq_open();
    long hi = 0;
    for (int i = 0; i < freq_n; i++) hi = MAX(hi, read_long(freq_fd[i]));
    if (hi > 0) {
      v[4] = freq_max > 0 ? CLAMP((int)(hi * 100 / freq_max), 0, 100) : 0;
      int d = (int)((hi + 50000) / 100000); /* decimas de GHz */
      int old = meter_val[4][0] ? (int)(atof(meter_val[4]) * 10 + .5) : -99;
      if (abs(d - old) >= 2) { snprintf(meter_val[4], sizeof meter_val[4], "%d.%d GHz", d / 10, d % 10); vdirty = true; }
      if (freq_max > 0) snprintf(meter_tip[4], sizeof meter_tip[4], "Processor speed: %.2f GHz (up to %.1f GHz)", hi / 1e6, freq_max / 1e6);
      else snprintf(meter_tip[4], sizeof meter_tip[4], "Processor speed: %.2f GHz", hi / 1e6);
    }
  }
  if (S.meter[0] && meter_read(0, buf, sizeof buf)) {
    unsigned long long tot = read_ull(buf, "MemTotal:"), av = read_ull(buf, "MemAvailable:");
    v[0] = tot ? (int)((tot - MIN(av, tot)) * 100 / tot) : 0;
    snprintf(meter_tip[0], sizeof meter_tip[0], "Memory: %.1f GB of %.1f GB (%d%%)", (tot - MIN(av, tot)) / 1048576.0, tot / 1048576.0, v[0]);
  }
  if (S.meter[1] && meter_read(1, buf, 512)) { /* solo hace falta el primer renglon */
    unsigned long long a[8] = {0};
    if (sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6], &a[7]) == 8) {
      unsigned long long all = 0, idle = a[3] + a[4];
      for (int i = 0; i < 8; i++) all += a[i];
      unsigned long long busy = all - idle;
      if (cpu_all && all > cpu_all) v[1] = (int)((busy - cpu_busy) * 100 / (all - cpu_all));
      snprintf(meter_tip[1], sizeof meter_tip[1], "Processor: %d%%", v[1]);
      cpu_busy = busy; cpu_all = all;
    }
  }
  if (S.meter[2] && meter_read(2, buf, sizeof buf)) {
    unsigned long long sum = 0, srx = 0;
    static unsigned long long last_rx;
    for (char *ln = buf, *nx; ln && *ln; ln = nx) {
      nx = strchr(ln, '\n');
      if (nx) *nx++ = 0;
      char *c = strchr(ln, ':'), *nm = ln;
      if (!c) continue;
      while (*nm == ' ') nm++;
      if (!strncmp(nm, "lo:", 3)) continue;
      unsigned long long rx = 0, tx = 0, x;
      if (sscanf(c + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &rx, &x, &x, &x, &x, &x, &x, &x, &tx) == 9) { sum += rx + tx; srx += rx; }
    }
    uint64_t now = now_ms();
    if (net_ms && now > net_ms && sum >= net_bytes) { /* escala logaritmica: 1 KB/s apenas se ve, 12 MB/s llena */
      double kbs = (double)(sum - net_bytes) / (now - net_ms);
      v[2] = CLAMP((int)(log10(1 + kbs) / log10(1 + 12500.0) * 100), 0, 100);
      double down = srx >= last_rx ? (double)(srx - last_rx) / (now - net_ms) : 0, up = MAX(0, kbs - down); /* KB/s */
      char a[24], b2[24];
      snprintf(a, sizeof a, down >= 1000 ? "%.1f MB/s" : "%.0f KB/s", down >= 1000 ? down / 1000 : down);
      snprintf(b2, sizeof b2, up >= 1000 ? "%.1f MB/s" : "%.0f KB/s", up >= 1000 ? up / 1000 : up);
      snprintf(meter_tip[2], sizeof meter_tip[2], "Network: down %s, up %s", a, b2);
    }
    last_rx = srx;
    net_bytes = sum; net_ms = now;
  }
  bool dirty = vdirty;
  for (int i = 0; i < NM; i++) {
    if (i >= 3) { meter_v[i] = v[i]; continue; } /* sin barrita: solo se repinta si cambia el numero */
    if (abs(v[i] - meter_v[i]) >= 3 || (!v[i]) != (!meter_v[i])) { meter_v[i] = v[i]; dirty = true; } /* cambios de 1-2 % no se notan */
  }
  if (dirty) meters_dirty();
  tooltip_update();
}
static bool meters_on(void) { for (int i = 0; i < NM; i++) if (S.meter[i]) return true; return false; }
static int meter_fire(sd_event_source *s, uint64_t t, void *u) {
  sd_event_source_unref(s);
  meter_t = NULL;
  if (!meters_on() || screens_off()) return 0;
  /* nadie las ve con la pantalla apagada o algo a pantalla completa: no leer ni repintar. Con bateria, cada 5 s */
  bool hidden = false;
  Win *w;
  wl_list_for_each(w, &wins, link) if (w->full && w->active && !w->min) hidden = true;
  if (!hidden) meter_sample();
  meter_t = timer_after(hidden ? 10000 : on_battery ? 5000 : 2000, meter_fire, NULL);
  sd_event_source_set_time_accuracy(meter_t, 500000); /* puede llegar 0.5 s tarde: se junta con otros despertares */
  return 0;
}
bool bar_meters_running(void) { return meter_t != NULL; }
void bar_meters_changed(void) {
  bool on = meters_on() && !screens_off();
  if (on && !meter_t) { cpu_all = 0; net_ms = 0; meter_sample(); meter_t = timer_after(2000, meter_fire, NULL); }
  else if (!on && meter_t) { sd_event_source_disable_unref(meter_t); meter_t = NULL; tooltip_hide(); }
  for (int i = 0; i < 3; i++) if (!S.meter[i] && meter_fd[i] >= 0) { close(meter_fd[i]); meter_fd[i] = -1; }
  for (int i = 3; i < NM; i++) if (!S.meter[i]) meter_val[i][0] = 0;
  hw_close();
  bar_dirty_all();
}
