/* settings/pg_bluetooth.c: pagina Bluetooth */
#include "settings/settings.h"

void pg_bluetooth(GtkWidget *b) {
  char *show = sh_out("bluetoothctl show");
  if (!strstr(show, "Controller")) { ui_text_row(b, "No Bluetooth adapter was found."); g_free(show); return; }
  gboolean on = strstr(show, "Powered: yes") != NULL;
  g_free(show);
  /* primero se avisa a la barra, que recuerda como dejarlo la proxima vez */
  g_autofree char *msg = g_build_filename(cfg_dir, "bin", "labwc-msg", NULL), *q = g_shell_quote(msg);
  g_autofree char *turn_on = g_strdup_printf("%s 'bluetooth on'; rfkill unblock bluetooth; bluetoothctl power on", q);
  g_autofree char *turn_off = g_strdup_printf("%s 'bluetooth off'; bluetoothctl power off", q);
  ui_cmd_switch(b, "Bluetooth", NULL, on, turn_on, turn_off, FALSE);
  if (!on) { ui_text_row(b, "Turn on Bluetooth to connect headphones, speakers, mice and other devices."); return; }
  ui_section(b, "Your devices");
  char *pl = sh_out("bluetoothctl devices Paired");
  char **ln = g_strsplit(pl, "\n", -1);
  int n = 0;
  GString *paired = g_string_new("");
  char *connected = sh_out("bluetoothctl devices Connected"); /* una sola consulta para todos */
  for (char **l = ln; *l; l++) {
    char mac[18] = "";
    if (strncmp(*l, "Device ", 7) || strlen(*l) < 25) continue;
    memcpy(mac, *l + 7, 17);
    const char *name = *l + 25;
    g_string_append_printf(paired, "%s ", mac);
    gboolean conn = strstr(connected, mac) != NULL;
    char *act = g_strdup_printf("bluetoothctl %s %s", conn ? "disconnect" : "connect", mac), *rm = g_strdup_printf("bluetoothctl remove %s", mac);
    ui_row(b, name, conn ? "Connected" : "Not connected",
        ui_hbox(ui_cmd_button(conn ? "Disconnect" : "Connect", act, conn ? "Disconnecting…" : "Connecting…", b),
            ui_cmd_button("Remove device", rm, "Removing…", b)));
    g_free(act); g_free(rm);
    n++;
  }
  if (!n) ui_text_row(b, "No devices yet.");
  g_strfreev(ln); g_free(pl); g_free(connected);
  ui_section(b, "Add a device");
  ui_row(b, "Find devices nearby", "Put the device in pairing mode first",
      ui_cmd_button("Search", "bluetoothctl --timeout 10 scan on", "Searching…", b));
  char *all = sh_out("bluetoothctl devices");
  ln = g_strsplit(all, "\n", -1);
  for (char **l = ln; *l; l++) {
    char mac[18] = "";
    if (strncmp(*l, "Device ", 7) || strlen(*l) < 25) continue;
    memcpy(mac, *l + 7, 17);
    const char *name = *l + 25;
    if (strstr(paired->str, mac)) continue;
    char dashed[18];
    g_strlcpy(dashed, mac, sizeof dashed);
    for (char *q = dashed; *q; q++) if (*q == ':') *q = '-';
    if (!strcmp(name, dashed)) continue; /* sin nombre: no se sabe que es */
    char *pair = g_strdup_printf("bluetoothctl --timeout 20 pair %s && bluetoothctl trust %s && bluetoothctl connect %s", mac, mac, mac);
    ui_row(b, name, NULL, ui_cmd_button("Pair", pair, "Pairing…", b));
    g_free(pair);
  }
  g_strfreev(ln); g_free(all);
  g_string_free(paired, TRUE);
}
