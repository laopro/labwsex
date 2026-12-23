/* settings/pg_datetime.c: pagina Date & time */
#include "settings/settings.h"

static void on_tz(GtkComboBox *c, gpointer box) {
  const char *tz = gtk_combo_box_get_active_id(c);
  if (!tz) return;
  char *q = g_shell_quote(tz), *cmd = g_strdup_printf("timedatectl set-timezone %s", q);
  sh_admin(cmd, box);
  g_free(q); g_free(cmd);
}
void pg_datetime(GtkWidget *b) {
  GDateTime *now = g_date_time_new_now_local();
  char *t = g_date_time_format(now, cfg_str("bar", "clock_24h", "false")[0] == 't' ? "%A, %B %-d, %Y   %H:%M" : "%A, %B %-d, %Y   %-I:%M %p");
  ui_section(b, "Current date and time");
  ui_text_row(b, t);
  g_free(t); g_date_time_unref(now);
  char *ntp = g_strstrip(sh_out("timedatectl show -p NTP --value"));
  ui_cmd_switch(b, "Set time automatically", "Uses an internet time server", !strcmp(ntp, "yes"), "timedatectl set-ntp true",
      "timedatectl set-ntp false", TRUE);
  g_free(ntp);
  char *cur = g_strstrip(sh_out("timedatectl show -p Timezone --value")), *all = sh_out("timedatectl list-timezones");
  GtkWidget *c = gtk_combo_box_text_new();
  char **ln = g_strsplit(all, "\n", -1);
  for (char **l = ln; *l; l++) if (**l) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), *l, *l);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), cur);
  g_signal_connect(c, "changed", G_CALLBACK(on_tz), b);
  ui_row(b, "Time zone", "Asks for your password", c);
  g_strfreev(ln); g_free(all); g_free(cur);
  ui_section(b, "Formats");
  ui_switch(b, "24-hour clock", NULL, "bar", "clock_24h", FALSE, FALSE);
  ui_switch(b, "Show the date on the taskbar", NULL, "bar", "show_date", TRUE, FALSE);
}
