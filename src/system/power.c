/* system/power.c: bloquear, suspender, hibernar, cerrar sesion, reiniciar y apagar (POWER, power_do), y el boton de encendido */
#include "system/system.h"

const PowerItem POWER[P_N] = {
    [P_LOCK] = {"Lock", "system-lock-screen-symbolic", "lock"},          [P_SLEEP] = {"Sleep", "system-suspend-symbolic", "suspend"},
    [P_HIBERNATE] = {"Hibernate", "system-hibernate-symbolic", "hibernate"}, [P_SIGN_OUT] = {"Sign out", "system-log-out-symbolic", "logout"},
    [P_RESTART] = {"Restart", "system-reboot-symbolic", "reboot"},       [P_SHUT_DOWN] = {"Shut down", "system-shutdown-symbolic", "poweroff"}};

static int can_hib = -1, can_sth = -1;
static bool logind_can(const char *m) {
  sd_bus_message *r = NULL;
  const char *v = NULL;
  bool ok = logind_call(m, &r) >= 0 && sd_bus_message_read(r, "s", &v) > 0 && !strcmp(v, "yes");
  sd_bus_message_unref(r);
  return ok;
}
bool can_hibernate(void) {
  if (can_hib < 0) can_hib = logind_can("CanHibernate");
  return can_hib;
}
/* logind no quiso (otra sesion abierta, una actualizacion en curso...): decir por que en vez de no hacer nada */
static int refused(sd_bus_message *m, void *label, sd_bus_error *e) {
  const sd_bus_error *err = sd_bus_message_get_error(m);
  if (err && !sd_bus_error_has_name(err, SD_BUS_ERROR_NO_REPLY)) notify_local("Power", "dialog-warning", label, err->message);
  return 0;
}
void power_do(const char *act) {
  int i = 0;
  while (i < P_N && strcmp(POWER[i].act, act)) i++;
  if (i == P_HIBERNATE && !can_hibernate()) i = P_SLEEP;
  const char *m = NULL;
  switch (i) {
  case P_LOCK: lock_now(); return;
  case P_SIGN_OUT: { /* lo mismo que "labwc --exit" */
    const char *pid = getenv("LABWC_PID");
    if (pid && atoi(pid) > 1) kill(atoi(pid), SIGTERM);
    return;
  }
  case P_SLEEP: /* y luego hibernar, si se eligio en Settings */
    if (can_sth < 0) can_sth = logind_can("CanSuspendThenHibernate");
    m = can_sth && !access("/etc/systemd/sleep.conf.d/labwc-ligero.conf", F_OK) ? "SuspendThenHibernate" : "Suspend";
    break;
  case P_HIBERNATE: m = "Hibernate"; break;
  case P_RESTART: m = "Reboot"; break;
  case P_SHUT_DOWN: m = "PowerOff"; break;
  }
  if (G.sys && m)
    sd_bus_call_method_async(G.sys, NULL, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, refused,
                             (void *)POWER[i].label, "b", 1);
}

/* el boton de encendido no apaga de golpe: abre el cuadro de Alt+F4 (rc.xml: XF86PowerOff), o el menu de la pantalla de bloqueo */
void power_key(void) {
  const char *a = S.power_button;
  if (!strcmp(a, "nothing")) return;
  if (strcmp(a, "menu")) { power_do(a); return; }
  if (lock_active()) lock_power_menu();
  else launcher_toggle(L_SHUTDOWN, false);
}
void take_power_key(void) {
  static int fd = -1;
  if (fd < 0) fd = logind_inhibit("handle-power-key", "The power button opens the shut down menu", "block");
}
