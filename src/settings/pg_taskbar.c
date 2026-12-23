/* settings/pg_taskbar.c: pagina Taskbar */
#include "settings/settings.h"

static void ui_meter_row(GtkWidget *b, const char *title, const char *k, const char *tk, const char *def) {
  GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *t = gtk_entry_new(), *s = gtk_switch_new();
  char *v = g_key_file_get_string(cfg_file, "bar", tk, NULL); /* vacio = solo la barrita */
  gtk_entry_set_text(GTK_ENTRY(t), v ? v : def);
  g_free(v);
  gtk_entry_set_placeholder_text(GTK_ENTRY(t), "No text");
  gtk_entry_set_width_chars(GTK_ENTRY(t), 10);
  g_signal_connect(t, "changed", G_CALLBACK(on_entry_text), cfg_key("bar", tk, FALSE));
  gtk_switch_set_active(GTK_SWITCH(s), cfg_bool("bar", k, FALSE));
  gtk_widget_set_valign(s, GTK_ALIGN_CENTER);
  g_signal_connect(s, "notify::active", G_CALLBACK(on_switch), cfg_key("bar", k, FALSE));
  gtk_box_pack_start(GTK_BOX(h), t, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(h), s, FALSE, FALSE, 0);
  ui_row(b, title, "Text next to the bar", h);
}

void pg_taskbar(GtkWidget *b) {
  ui_section(b, "Position");
  ui_combo(b, "Taskbar location", NULL, "bar", "position", "bottom", TRUE, "bottom", "Bottom", "top", "Top", NULL);
  ui_spin(b, "Height", "In pixels (default 40)", "bar", "height", 40, 28, 64, TRUE);
  ui_switch(b, "Show taskbar on all displays", "Off: only on the laptop screen (or the first one)", "bar", "all_displays", TRUE, TRUE);
  ui_section(b, "Apps on the taskbar");
  ui_switch(b, "Show labels", "Off: only icons, like Windows", "bar", "labels", TRUE, FALSE);
  ui_switch(b, "Combine buttons", "Windows of the same app share one button", "bar", "combine", FALSE, FALSE);
  ui_switch(b, "Window thumbnails", "Turn off to show only icons and titles on hover", "bar", "window_thumbnails", TRUE, FALSE);
  ui_section(b, "Start button");
  start_button(b);
  ui_section(b, "Clock");
  ui_switch(b, "24-hour clock", NULL, "bar", "clock_24h", FALSE, FALSE);
  ui_switch(b, "Show the date", NULL, "bar", "show_date", TRUE, FALSE);
  ui_section(b, "Buttons");
  ui_switch(b, "Battery percentage", "Next to the battery icon", "bar", "battery_percent", FALSE, FALSE);
  ui_switch(b, "Always show all icons in the notification area", "Off: you can drag icons into the ^ box to hide them", "bar", "tray_all", FALSE, FALSE);
  ui_switch(b, "Network", "Off: it goes in the ^ box", "bar", "show_network", TRUE, FALSE);
  ui_switch(b, "Volume", "Off: it goes in the ^ box", "bar", "show_volume", TRUE, FALSE);
  ui_switch(b, "Battery", "Off: it goes in the ^ box", "bar", "show_battery", TRUE, FALSE);
  ui_switch(b, "Bluetooth", "Off: it goes in the ^ box", "bar", "show_bluetooth", FALSE, FALSE);
  ui_switch(b, "Keyboard language", "Only when you use more than one", "bar", "show_layout", TRUE, FALSE);
  ui_switch(b, "Power", NULL, "bar", "show_power", FALSE, FALSE);
  ui_switch(b, "Show desktop", "The small button at the far end", "bar", "show_desktop_button", TRUE, FALSE);
  ui_section(b, "System monitor");
  ui_meter_row(b, "Memory (RAM)", "meter_ram", "meter_ram_text", "RAM");
  ui_meter_row(b, "Processor (CPU)", "meter_cpu", "meter_cpu_text", "CPU");
  ui_meter_row(b, "Network use", "meter_net", "meter_net_text", "NET");
  ui_switch(b, "Processor temperature", "Shows the number, like 54°C", "bar", "meter_temp", FALSE, FALSE);
  ui_switch(b, "Processor speed", "The fastest core right now, in GHz", "bar", "meter_freq", FALSE, FALSE);
}
