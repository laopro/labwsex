/* settings/pg_power.c: pagina Power (bateria e hibernar) */
#include "settings/settings.h"

static gboolean logind_yes(const char *m) {
  GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
  GVariant *r = c ? g_dbus_connection_call_sync(c, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", m, NULL,
                                                G_VARIANT_TYPE("(s)"), 0, 2000, NULL, NULL) : NULL;
  const char *v = NULL;
  if (r) g_variant_get(r, "(&s)", &v);
  gboolean ok = v && !strcmp(v, "yes");
  if (r) g_variant_unref(r);
  if (c) g_object_unref(c);
  return ok;
}
static gboolean has_battery(void) {
  GDir *d = g_dir_open("/sys/class/power_supply", 0, NULL);
  const char *n;
  gboolean r = FALSE;
  while (d && !r && (n = g_dir_read_name(d))) {
    char *p = g_build_filename("/sys/class/power_supply", n, "type", NULL), *t = NULL, *sp = g_build_filename("/sys/class/power_supply", n, "scope", NULL), *sc = NULL;
    g_file_get_contents(p, &t, NULL, NULL);
    g_file_get_contents(sp, &sc, NULL, NULL);
    r = t && g_str_has_prefix(t, "Battery") && !(sc && g_str_has_prefix(sc, "Device"));
    g_free(p); g_free(t); g_free(sp); g_free(sc);
  }
  if (d) g_dir_close(d);
  return r;
}
/* el tiempo antes de hibernar lo lee el sistema (systemd): se escribe con sudo en una terminal */
static void on_hibernate(GtkComboBox *c, gpointer u) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (!id) return;
  int min = atoi(id);
  g_key_file_set_integer(cfg_file, "power", "hibernate_after", min);
  cfg_changed(FALSE);
  char *script = min > 0 ? g_strdup_printf("mkdir -p /etc/systemd/sleep.conf.d /etc/systemd/logind.conf.d && "
                                           "printf '[Sleep]\\nHibernateDelaySec=%dmin\\n' > /etc/systemd/sleep.conf.d/labwc-ligero.conf && "
                                           "printf '[Login]\\nHandleLidSwitch=suspend-then-hibernate\\n' > /etc/systemd/logind.conf.d/labwc-ligero.conf && "
                                           "systemctl kill -s HUP systemd-logind", min)
                         : g_strdup("rm -f /etc/systemd/sleep.conf.d/labwc-ligero.conf /etc/systemd/logind.conf.d/labwc-ligero.conf && "
                                    "systemctl kill -s HUP systemd-logind");
  char *cmd = g_strdup_printf("echo 'Saving the sleep setting for the whole system (asks for your password).'; echo; "
                              "if sudo sh -c \"%s\"; then echo Done.; else echo 'Not saved.'; fi; sleep 2", script);
  const char *v[] = {"foot", "-T", "Sleep settings", "-W", "70x8", "sh", "-c", cmd, NULL};
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_free(script); g_free(cmd);
}
static void power_page(GtkWidget *b) {
  gboolean hib = logind_yes("CanHibernate");
  ui_section(b, "Power button");
  if (hib)
    ui_combo(b, "When I press the power button", NULL, "power", "button", "menu", FALSE, "menu", "Ask me", "suspend", "Sleep",
          "hibernate", "Hibernate", "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
  else
    ui_combo(b, "When I press the power button", NULL, "power", "button", "menu", FALSE, "menu", "Ask me", "suspend", "Sleep",
          "poweroff", "Shut down", "lock", "Lock", "nothing", "Do nothing", NULL);
  if (has_battery()) {
    ui_section(b, "Battery");
    ui_combo(b, "Battery saver", "Lower brightness and power use until you plug in", "battery", "saver", "20", FALSE, "0", "Off", "10", "At 10%",
          "20", "At 20%", "30", "At 30%", "50", "At 50%", NULL);
    ui_combo(b, "Low battery warning", NULL, "battery", "low", "15", FALSE, "0", "Off", "10", "At 10%", "15", "At 15%", "20", "At 20%", "25", "At 25%",
          "30", "At 30%", NULL);
    ui_combo(b, "Critical battery level", NULL, "battery", "critical", "5", FALSE, "0", "Off", "3", "3%", "5", "5%", "7", "7%", "10", "10%", NULL);
    if (hib)
      ui_combo(b, "At critical level", "One minute after the warning, if it's still unplugged", "battery", "critical_action", "suspend", FALSE, "suspend",
            "Sleep", "hibernate", "Hibernate", "poweroff", "Shut down", "none", "Only warn", NULL);
    else
      ui_combo(b, "At critical level", "One minute after the warning, if it's still unplugged", "battery", "critical_action", "suspend", FALSE, "suspend",
            "Sleep", "poweroff", "Shut down", "none", "Only warn", NULL);
  }
  ui_section(b, "Hibernate");
  if (!hib) {
    GtkWidget *l = gtk_label_new("Not available");
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim");
    ui_row(b, "Hibernate", "This computer can't hibernate (it needs swap on disk as big as the RAM)", l);
    return;
  }
  GtkWidget *c = gtk_combo_box_text_new();
  const char *opt[][2] = {{"0", "Never"}, {"30", "30 minutes"}, {"60", "1 hour"}, {"120", "2 hours"}, {"180", "3 hours"}, {"360", "6 hours"}};
  for (guint i = 0; i < G_N_ELEMENTS(opt); i++) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), opt[i][0], opt[i][1]);
  char *cur = g_strdup_printf("%d", cfg_int("power", "hibernate_after", 0));
  if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur)) { gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), cur, cur); gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur); }
  g_free(cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_hibernate), NULL);
  ui_row(b, "Hibernate after sleeping for", "Saves everything to disk and turns off, so a sleeping laptop doesn't run out of battery", c);
}

void update_now(GtkButton *button, gpointer data) {
  char *cmd = g_build_filename(g_get_home_dir(), ".local/bin/labwsex", NULL);
  const char *v[] = {"foot", "-T", "Update", "sh", "-c", "\"$0\" check --interactive; echo; printf 'Press Enter to close'; read x", cmd, NULL};
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
  g_free(cmd);
}

void pg_power(GtkWidget *b) {
  ui_section(b, "When I'm away");
  ui_switch(b, "Dim the screen before", "Lowers the brightness 30 seconds before locking or sleeping", "power", "dim_before_lock", TRUE, FALSE);
  ui_combo(b, "Lock the screen after", "Videos playing keep it awake", "power", "lock_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10", "10 minutes",
        "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  gboolean bat = has_battery();
  ui_combo(b, bat ? "Turn off the screen after (on battery)" : "Turn off the screen after", "Saves the most battery. Move the mouse to turn it on",
        "power", bat ? "screen_off_minutes_battery" : "screen_off_minutes", bat ? "5" : "10", FALSE, "0", "Never", "1", "1 minute", "2", "2 minutes",
        "3", "3 minutes", "5", "5 minutes", "10", "10 minutes", "15", "15 minutes", "30", "30 minutes", NULL);
  if (bat)
    ui_combo(b, "Turn off the screen after (plugged in)", NULL, "power", "screen_off_minutes", "10", FALSE, "0", "Never", "5", "5 minutes", "10",
          "10 minutes", "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  if (bat)
    ui_combo(b, "Sleep after (on battery)", NULL, "power", "suspend_minutes_battery", "15", FALSE, "0", "Never", "5", "5 minutes", "10", "10 minutes",
          "15", "15 minutes", "30", "30 minutes", "60", "1 hour", NULL);
  ui_combo(b, bat ? "Sleep after (plugged in)" : "Sleep after", NULL, "power", "suspend_minutes", "30", FALSE, "0", "Never", "15", "15 minutes", "30",
        "30 minutes", "60", "1 hour", "120", "2 hours", NULL);
  power_page(b);
}
