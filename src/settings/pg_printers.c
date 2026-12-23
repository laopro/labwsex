/* settings/pg_printers.c: pagina Printers */
#include "settings/settings.h"

void pg_printers(GtkWidget *b) {
  ui_section(b, "Printers and print jobs");
  g_autofree char *tool = g_find_program_in_path("system-config-printer");
  if (tool) {
    GtkWidget *open = gtk_button_new_with_label("Open");
    g_signal_connect_swapped(open, "clicked", G_CALLBACK(run_sh), "system-config-printer");
    ui_row(b, "Printer settings", "Add printers and change defaults", open);
  }
  GtkWidget *cups = gtk_button_new_with_label("Open CUPS");
  g_signal_connect(cups, "clicked", G_CALLBACK(open_uri), "http://localhost:631/");
  ui_row(b, "Local print server", "Requires CUPS and its web interface on this computer", cups);
  g_autofree char *lpstat = g_find_program_in_path("lpstat");
  if (lpstat) {
    g_autofree char *status = sh_out("LC_ALL=C timeout 3 lpstat -p -d 2>&1");
    ui_text_row(b, g_strstrip(status));
    GtkWidget *refresh = gtk_button_new_with_label("Refresh");
    g_signal_connect_swapped(refresh, "clicked", G_CALLBACK(page_refresh), b);
    gtk_box_pack_start(GTK_BOX(b), refresh, FALSE, FALSE, 0);
  } else ui_text_row(b, "Install the CUPS client tools to list printers here.");
}
