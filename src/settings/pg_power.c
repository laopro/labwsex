/* settings/pg_power.c: pagina Power: pantalla, suspender, tapa, modo de energia y bateria */
#include "settings/settings.h"

static GDBusConnection *sys_bus(void) {
  static GDBusConnection *c;
  return c ? c : (c = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL));
}
static gboolean logind_yes(const char *m) {
  g_autoptr(GVariant) r = sys_bus() ? g_dbus_connection_call_sync(sys_bus(), "org.freedesktop.login1", "/org/freedesktop/login1",
                                      "org.freedesktop.login1.Manager", m, NULL, G_VARIANT_TYPE("(s)"), 0, 2000, NULL, NULL) : NULL;
  const char *v = NULL;
  if (r) g_variant_get(r, "(&s)", &v);
  return v && !strcmp(v, "yes");
}
static GVariant *prop(const char *who, const char *path, const char *iface, const char *name) {
  g_autoptr(GVariant) r = sys_bus() ? g_dbus_connection_call_sync(sys_bus(), who, path, "org.freedesktop.DBus.Properties", "Get",
                                      g_variant_new("(ss)", iface, name), G_VARIANT_TYPE("(v)"), 0, 2000, NULL, NULL) : NULL;
  GVariant *v = NULL;
  if (r) g_variant_get(r, "(v)", &v);
  return v;
}
#define UP "org.freedesktop.UPower"
static gboolean yes(const char *path, const char *iface, const char *name) {
  g_autoptr(GVariant) v = prop(UP, path, iface, name);
  return v && g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(v);
}
static gboolean has_battery(void) {
  GDir *d = g_dir_open("/sys/class/power_supply", 0, NULL);
  const char *n;
  gboolean r = FALSE;
  while (d && !r && (n = g_dir_read_name(d))) {
    char *p = g_build_filename("/sys/class/power_supply", n, "type", NULL), *t = NULL;
    char *sp = g_build_filename("/sys/class/power_supply", n, "scope", NULL), *sc = NULL;
    g_file_get_contents(p, &t, NULL, NULL);
    g_file_get_contents(sp, &sc, NULL, NULL);
    r = t && g_str_has_prefix(t, "Battery") && !(sc && g_str_has_prefix(sc, "Device"));
    g_free(p); g_free(t); g_free(sp); g_free(sc);
  }
  if (d) g_dir_close(d);
  return r;
}
/* el tiempo antes de hibernar es del sistema (systemd): se lee y se escribe ahi, con contrasena. Sin copia propia que pueda mentir */
#define SLEEP_CONF "/etc/systemd/sleep.conf.d/labwc-ligero.conf"
#define LID_CONF "/etc/systemd/logind.conf.d/labwc-ligero.conf"
static int hibernate_after(void) { /* minutos; 0: nunca */
  g_autofree char *t = NULL;
  const char *v = g_file_get_contents(SLEEP_CONF, &t, NULL, NULL) ? strstr(t, "HibernateDelaySec=") : NULL;
  return v ? atoi(v + 18) : 0;
}
static void on_hibernate(GtkComboBox *c, gpointer box) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (!id) return;
  int min = atoi(id);
  g_autofree char *write = g_strdup_printf("mkdir -p /etc/systemd/sleep.conf.d /etc/systemd/logind.conf.d && "
                                           "printf \"[Sleep]\\nHibernateDelaySec=%dmin\\n\" > " SLEEP_CONF " && "
                                           "printf \"[Login]\\nHandleLidSwitch=suspend-then-hibernate\\n\" > " LID_CONF, min);
  g_autofree char *cmd = g_strdup_printf("sudo sh -c '%s && systemctl kill -s HUP systemd-logind'", min > 0 ? write : "rm -f " SLEEP_CONF " " LID_CONF);
  sh_admin(cmd, box); /* al cerrar la terminal la pagina se rehace con lo que quedo de verdad */
}
static void hibernate_row(GtkWidget *b, gboolean hib) {
  if (!hib) {
    GtkWidget *l = gtk_label_new("Not available");
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
    ui_row(b, "Hibernate", "This computer can't hibernate (it needs swap on disk as big as the RAM)", l);
    return;
  }
  GtkWidget *c = gtk_combo_box_text_new();
  const char *opt[][2] = {{"0", "Never"}, {"30", "30 minutes"}, {"60", "1 hour"}, {"120", "2 hours"}, {"180", "3 hours"}, {"360", "6 hours"}};
  for (guint i = 0; i < G_N_ELEMENTS(opt); i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), opt[i][0], opt[i][1]);
  g_autofree char *cur = g_strdup_printf("%d", hibernate_after());
  combo_show(c, cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_hibernate), b);
  ui_row(b, "Hibernate after sleeping for", "Saves everything to disk and turns off, so a sleeping laptop doesn't run out of battery", c);
}

/* limite de carga: lo guarda y lo aplica UPower, solo en los equipos que saben hacerlo */
static void on_limit(GObject *s, GParamSpec *p, gpointer path);
static void limit_done(GObject *c, GAsyncResult *r, gpointer s) {
  g_autoptr(GError) e = NULL;
  g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(c), r, &e);
  if (e) {
    g_signal_handlers_block_matched(s, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, on_limit, NULL);
    gtk_switch_set_active(s, !gtk_switch_get_active(s));
    g_signal_handlers_unblock_matched(s, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, on_limit, NULL);
    ui_message(GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "The charge limit could not be changed", e->message);
  }
  g_object_unref(s);
}
static void on_limit(GObject *s, GParamSpec *p, gpointer path) {
  g_dbus_connection_call(sys_bus(), UP, path, UP ".Device", "EnableChargeThreshold", g_variant_new("(b)", gtk_switch_get_active(GTK_SWITCH(s))), NULL, 0,
                         5000, NULL, limit_done, g_object_ref(s));
}
static void limit_row(GtkWidget *b) {
  g_autoptr(GVariant) r = sys_bus() ? g_dbus_connection_call_sync(sys_bus(), UP, "/org/freedesktop/UPower", UP, "EnumerateDevices", NULL,
                                      G_VARIANT_TYPE("(ao)"), 0, 2000, NULL, NULL) : NULL;
  if (!r) return;
  g_autoptr(GVariant) all = g_variant_get_child_value(r, 0);
  GVariantIter it;
  const char *path;
  g_variant_iter_init(&it, all);
  while (g_variant_iter_next(&it, "&o", &path)) {
    if (!strstr(path, "battery") || !yes(path, UP ".Device", "ChargeThresholdSupported")) continue;
    GtkWidget *s = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(s), yes(path, UP ".Device", "ChargeThresholdEnabled"));
    g_signal_connect_data(s, "notify::active", G_CALLBACK(on_limit), g_strdup(path), (GClosureNotify)(void (*)(void))g_free, 0);
    ui_row(b, "Limit battery charging", "Stops before 100% so the battery lasts more years. For a laptop that is almost always plugged in", ui_onoff(s));
    return;
  }
}
static void mode_rows(GtkWidget *b) {
  g_autoptr(GVariant) v = prop("org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", "org.freedesktop.UPower.PowerProfiles",
                               "Profiles");
  if (!v) return; /* sin power-profiles-daemon */
  g_autofree char *have = g_variant_print(v, FALSE);
  const char *best = strstr(have, "'performance'") ? "performance" : "";
  ui_section(b, "Power mode");
  for (int plugged = 0; plugged < 2; plugged++)
    ui_combo(b, plugged ? "Plugged in" : "On battery", plugged ? NULL : "Changes by itself when you plug in or unplug. The battery panel sets it too",
             "power", plugged ? "mode_plugged" : "mode_battery", "keep", FALSE, "keep", "Don't change", "power-saver", "Best battery life",
             "balanced", "Balanced", best, "Best performance", NULL);
}
static void lid_row(GtkWidget *b, const char *title, const char *sub, gboolean plugged, gboolean hib) {
  ui_combo(b, title, sub, "power", plugged ? "lid_plugged" : "lid_battery", "suspend", FALSE, "suspend", "Sleep", hib ? "hibernate" : "", "Hibernate",
           "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
}

void update_now(GtkButton *button, gpointer data) {
  char *cmd = g_build_filename(g_get_home_dir(), ".local/bin/labwsex", NULL);
  const char *v[] = {"foot", "-T", "Update", "sh", "-c", "\"$0\" check --interactive; echo; printf 'Press Enter to close'; read x", cmd, NULL};
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_free(cmd);
}

void pg_power(GtkWidget *b) {
  gboolean bat = has_battery(), hib = logind_yes("CanHibernate");
  ui_section(b, "Screen");
  ui_combo(b, bat ? "On battery, turn off after" : "Turn off after", "Move the mouse to turn it on. Videos playing keep it on",
        "power", bat ? "screen_off_minutes_battery" : "screen_off_minutes", bat ? "5" : "10", FALSE, "0", "Never", "1", "1 minute", "2", "2 minutes",
        "3", "3 minutes", "5", "5 minutes", "10", "10 minutes", "15", "15 minutes", "30", "30 minutes", NULL);
  if (bat)
    ui_combo(b, "Plugged in, turn off after", NULL, "power", "screen_off_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10",
          "10 minutes", "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  ui_combo(b, "Lock after", "Videos and music playing keep it unlocked", "power", "lock_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10",
        "10 minutes", "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  ui_switch(b, "Turn off sooner when locked", "One minute after you stop using it", "power", "screen_off_locked", TRUE, FALSE);
  ui_switch(b, "Dim first", "Lowers the brightness 15 seconds before", "power", "dim_before_lock", TRUE, FALSE);

  ui_section(b, "Sleep");
  if (bat)
    ui_combo(b, "On battery, sleep after", NULL, "power", "suspend_minutes_battery", "15", FALSE, "0", "Never", "5", "5 minutes", "10", "10 minutes",
          "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  ui_combo(b, bat ? "Plugged in, sleep after" : "Sleep after", NULL, "power", "suspend_minutes", "30", FALSE, "0", "Never", "15", "15 minutes", "30",
        "30 minutes", "60", "1 hour", "120", "2 hours", NULL);
  hibernate_row(b, hib);

  gboolean lid = yes("/org/freedesktop/UPower", UP, "LidIsPresent");
  ui_section(b, lid ? "Power button and lid" : "Power button");
  ui_combo(b, "When I press the power button", NULL, "power", "button", "menu", FALSE, "menu", "Ask me", "suspend", "Sleep",
           hib ? "hibernate" : "", "Hibernate", "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
  if (lid) {
    lid_row(b, "On battery, when I close the lid", "With another screen connected it stays on", FALSE, hib);
    lid_row(b, "Plugged in, when I close the lid", NULL, TRUE, hib);
  }

  if (!bat) return;
  mode_rows(b);
  ui_section(b, "Battery");
  ui_combo(b, "Battery saver", "Lowers brightness and power use until you plug in", "battery", "saver", "20", FALSE, "0", "Never", "10", "Below 10%",
        "20", "Below 20%", "30", "Below 30%", "40", "Below 40%", "50", "Below 50%", "100", "Always on battery", NULL);
  ui_combo(b, "Low battery warning", NULL, "battery", "low", "15", FALSE, "0", "Off", "10", "At 10%", "15", "At 15%", "20", "At 20%", "25", "At 25%",
        "30", "At 30%", NULL);
  ui_combo(b, "Critical battery level", NULL, "battery", "critical", "5", FALSE, "0", "Off", "3", "3%", "5", "5%", "7", "7%", "10", "10%", NULL);
  ui_combo(b, "At critical level", "One minute after the warning, if it's still unplugged", "battery", "critical_action", "suspend", FALSE, "suspend",
           "Sleep", hib ? "hibernate" : "", "Hibernate", "poweroff", "Shut down", "none", "Only warn", NULL);
  limit_row(b);
}
