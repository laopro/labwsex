/* settings/pg_network.c: pagina Network */
#include "settings/settings.h"

static char **nm_fields(const char *line) { /* nmcli -t: separado por ':' y '\:' dentro del texto */
  GPtrArray *f = g_ptr_array_new();
  GString *cur = g_string_new("");
  for (const char *c = line; *c; c++) {
    if (*c == '\\' && c[1]) { g_string_append_c(cur, *++c); continue; }
    if (*c == ':') { g_ptr_array_add(f, g_string_free(cur, FALSE)); cur = g_string_new(""); continue; }
    g_string_append_c(cur, *c);
  }
  g_ptr_array_add(f, g_string_free(cur, FALSE));
  g_ptr_array_add(f, NULL);
  return (char **)g_ptr_array_free(f, FALSE);
}
static void wifi_connect(GtkButton *btn, gpointer box) {
  const char *ssid = g_object_get_data(G_OBJECT(btn), "ssid");
  gboolean known = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "known")), sec = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "sec"));
  char *q = g_shell_quote(ssid), *cmd = NULL;
  if (known) cmd = g_strdup_printf("nmcli connection up id %s", q);
  else if (!sec) cmd = g_strdup_printf("nmcli device wifi connect %s", q);
  else {
    GtkWidget *d = gtk_dialog_new_with_buttons("Connect", GTK_WINDOW(main_win), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Connect",
        GTK_RESPONSE_OK, NULL);
    GtkWidget *ca = gtk_dialog_get_content_area(GTK_DIALOG(d)), *e = gtk_entry_new();
    char *t = g_strdup_printf("Enter the network security key for \"%s\"", ssid);
    GtkWidget *l = gtk_label_new(t);
    g_free(t);
    gtk_entry_set_visibility(GTK_ENTRY(e), FALSE);
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_container_set_border_width(GTK_CONTAINER(ca), 16);
    gtk_box_set_spacing(GTK_BOX(ca), 10);
    gtk_container_add(GTK_CONTAINER(ca), l);
    gtk_container_add(GTK_CONTAINER(ca), e);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK && *gtk_entry_get_text(GTK_ENTRY(e))) {
      /* la clave no va en la orden, que cualquier programa puede leer: nmcli la pregunta */
      g_setenv("WIFI_KEY", gtk_entry_get_text(GTK_ENTRY(e)), TRUE);
      cmd = g_strdup_printf("printf '%%s\\n' \"$WIFI_KEY\" | nmcli --ask device wifi connect %s", q);
    }
    gtk_widget_destroy(d);
  }
  if (cmd) { gtk_widget_set_sensitive(GTK_WIDGET(btn), FALSE); gtk_button_set_label(btn, "Connecting…"); sh_async(cmd, box); }
  g_unsetenv("WIFI_KEY");
  g_free(q); g_free(cmd);
}
void pg_network(GtkWidget *b) {
  g_autofree char *connectivity = sh_out("LC_ALL=C nmcli -t -f CONNECTIVITY general status");
  if (!strcmp(g_strstrip(connectivity), "portal") || !strcmp(connectivity, "limited")) {
    GtkWidget *login = gtk_button_new_with_label("Open browser");
    g_signal_connect(login, "clicked", G_CALLBACK(open_uri), "http://example.com/");
    ui_row(b, "Network sign-in", "Open an HTTP page so the network can show its sign-in screen.", login);
  }
  char *radio = g_strstrip(sh_out("LC_ALL=C nmcli radio wifi"));
  if (!*radio) { ui_text_row(b, "NetworkManager is not running."); g_free(radio); return; }
  gboolean on = !strcmp(radio, "enabled");
  g_free(radio);
  ui_section(b, "Status");
  char *act = sh_out("nmcli -t -f NAME,TYPE connection show --active");
  char **ln = g_strsplit(act, "\n", -1);
  int n = 0;
  for (char **l = ln; *l; l++) {
    char **f = nm_fields(*l);
    if (f[0] && f[1] && *f[0] && !strstr(f[1], "loopback") && !strstr(f[1], "bridge") && !strstr(f[1], "tun")) {
      gboolean wifi = strstr(f[1], "wireless") != NULL;
      char *q = g_shell_quote(f[0]), *dn = g_strdup_printf("nmcli connection down id %s", q);
      ui_item(b, f[0], wifi ? "Connected · Wi-Fi" : "Connected · Ethernet", ui_cmd_button("Disconnect", dn, "Disconnecting…", b));
      g_free(dn); g_free(q);
      n++;
    }
    g_strfreev(f);
  }
  if (!n) ui_text_row(b, "You're not connected to any network.");
  g_strfreev(ln); g_free(act);
  ui_section(b, "Wi-Fi");
  g_autofree char *types = sh_out("LC_ALL=C nmcli -t -f TYPE device status");
  if (!g_str_has_prefix(types, "wifi\n") && !strstr(types, "\nwifi\n")) { ui_text_row(b, "No Wi-Fi adapter detected."); return; }
  ui_cmd_switch(b, "Wi-Fi", NULL, on, "nmcli radio wifi on", "nmcli radio wifi off", FALSE);
  if (!on) return;
  char *saved = sh_out("nmcli -t -f NAME,TYPE connection show");
  GString *known = g_string_new("\n");
  ln = g_strsplit(saved, "\n", -1);
  for (char **l = ln; *l; l++) {
    char **f = nm_fields(*l);
    if (f[0] && f[1] && strstr(f[1], "wireless")) g_string_append_printf(known, "%s\n", f[0]);
    g_strfreev(f);
  }
  g_strfreev(ln); g_free(saved);
  ui_row(b, "Available networks", NULL, ui_cmd_button("Refresh", "nmcli device wifi list --rescan yes", "Searching…", b));
  char *list = sh_out("nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list --rescan no");
  ln = g_strsplit(list, "\n", -1);
  GString *seen = g_string_new("\n");
  n = 0;
  for (char **l = ln; *l && n < 15; l++) {
    char **f = nm_fields(*l);
    if (f[0] && f[1] && f[2] && f[3] && *f[1]) {
      char *k = g_strdup_printf("\n%s\n", f[1]);
      if (!strstr(seen->str, k)) {
        g_string_append_printf(seen, "%s\n", f[1]);
        gboolean use = !strcmp(f[0], "*"), sec = *f[3] && strcmp(f[3], "--"), kn = strstr(known->str, k) != NULL;
        char *sub = g_strdup_printf("%s%s · Signal %s%%", use ? "Connected · " : "", sec ? "Secured" : "Open", f[2]);
        GtkWidget *w;
        if (use) w = gtk_label_new("");
        else {
          w = gtk_button_new_with_label("Connect");
          g_object_set_data_full(G_OBJECT(w), "ssid", g_strdup(f[1]), g_free);
          g_object_set_data(G_OBJECT(w), "known", GINT_TO_POINTER(kn));
          g_object_set_data(G_OBJECT(w), "sec", GINT_TO_POINTER(sec));
          g_signal_connect(w, "clicked", G_CALLBACK(wifi_connect), b);
        }
        ui_item(b, f[1], sub, w);
        g_free(sub);
        n++;
      }
      g_free(k);
    }
    g_strfreev(f);
  }
  if (!n) ui_text_row(b, "No networks found.");
  g_strfreev(ln); g_free(list); g_string_free(seen, TRUE);
  ui_section(b, "Known networks");
  ln = g_strsplit(known->str, "\n", -1);
  n = 0;
  for (char **l = ln; *l; l++) {
    if (!**l) continue;
    char *q = g_shell_quote(*l), *c = g_strdup_printf("nmcli connection delete id %s", q);
    ui_item(b, *l, NULL, ui_cmd_button("Forget", c, "Forgetting…", b));
    g_free(q); g_free(c);
    n++;
  }
  if (!n) ui_text_row(b, "No saved networks.");
  g_strfreev(ln); g_string_free(known, TRUE);
}
