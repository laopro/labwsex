/* system/power.c: suspender, hibernar, apagar y el boton de encendido (logind) */
#include "system/system.h"

/* suspender (y luego hibernar si se eligio en Settings), hibernar o apagar, por logind */
static int can_hib = -1, can_sth = -1;
static bool logind_can(const char *m) {
  sd_bus_message *r = NULL;
  const char *v = NULL;
  bool ok = G.sys && sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL, &r, "") >= 0 &&
            sd_bus_message_read(r, "s", &v) > 0 && !strcmp(v, "yes");
  sd_bus_message_unref(r);
  return ok;
}
bool can_hibernate(void) {
  if (can_hib < 0) can_hib = logind_can("CanHibernate");
  return can_hib;
}
void power_do(const char *what) {
  const char *m = !strcmp(what, "hibernate") ? "Hibernate" : !strcmp(what, "poweroff") ? "PowerOff" : "Suspend";
  if (!strcmp(m, "Suspend") && S.hib_after > 0) {
    if (can_sth < 0) can_sth = logind_can("CanSuspendThenHibernate");
    if (can_sth) m = "SuspendThenHibernate";
  }
  if (!strcmp(m, "Hibernate") && !can_hibernate()) m = "Suspend";
  if (G.sys) sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL, NULL, "b", 0);
}

/* el boton de encendido no apaga de golpe: abre el menu de Alt+F4 (rc.xml: XF86PowerOff), o el de la pantalla de bloqueo */
static int pwrkey_fd = -1;
void power_key(void) {
  const char *a = S.power_button;
  if (!strcmp(a, "nothing")) return;
  if (!strcmp(a, "suspend") || !strcmp(a, "hibernate")) { power_do(a); return; }
  if (!strcmp(a, "poweroff")) { const char *v[] = {"systemctl", "poweroff", NULL}; spawn(v, -1); return; }
  if (lock_active()) { if (strcmp(a, "lock")) lock_power_menu(); return; }
  if (!strcmp(a, "lock")) lock_now();
  else launcher_toggle(L_SHUTDOWN, false);
}
void take_power_key(void) {
  if (pwrkey_fd >= 0 || !G.sys) return;
  sd_bus_message *r = NULL;
  int fd;
  if (sd_bus_call_method(G.sys, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit", NULL, &r, "ssss",
                         "handle-power-key", "labwc", "The power button opens the shut down menu", "block") >= 0 &&
      sd_bus_message_read(r, "h", &fd) > 0)
    pwrkey_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  sd_bus_message_unref(r);
}
