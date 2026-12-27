/* settings/pg_personalization.c: pagina Personalization */
#include "settings/settings.h"

void pg_personalization(GtkWidget *b) {
  ui_section(b, "Colors");
  GtkWidget *cb = gtk_color_button_new();
  GdkRGBA rgba;
  char *accent = cfg_str("appearance", "accent", "#0078d4");
  gdk_rgba_parse(&rgba, accent);
  gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(cb), &rgba);
  g_signal_connect(cb, "color-set", G_CALLBACK(on_color), cfg_key("appearance", "accent", TRUE));
  ui_row(b, "Accent color", "Start button, selected items and highlights", cb);
  ui_section(b, "Background");
  ui_button(b, "Wallpaper", "A picture or a solid color", "Change...", G_CALLBACK(wallpaper));
  ui_button(b, "Lock screen", "Same picture as the desktop unless you pick another", "Change...", G_CALLBACK(lock_bg));
  GtkWidget *dm = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 80, 5);
  gtk_scale_set_value_pos(GTK_SCALE(dm), GTK_POS_LEFT);
  gtk_scale_set_digits(GTK_SCALE(dm), 0);
  gtk_widget_set_size_request(dm, 220, -1);
  gtk_range_set_value(GTK_RANGE(dm), cfg_int("lock", "dim", 40));
  g_signal_connect(dm, "value-changed", G_CALLBACK(on_dim), NULL);
  ui_row(b, "Lock screen dimming", "How much darker the picture looks when locked (%)", dm);
  ui_section(b, "Desktop");
  ui_switch(b, "Desktop icons", "The files in your Desktop folder", "desktop", "show_icons", TRUE, FALSE);
  ui_switch(b, "Recycle Bin", "Shown on the desktop", "desktop", "show_recycle_bin", TRUE, FALSE);
  ui_section(b, "Windows");
  ui_switch(b, "Move windows with Alt", "Hold Alt and drag with the left button to move, right button to resize, double-click to maximize", "windows",
      "alt_drag", FALSE, TRUE);
  ui_combo(b, "Switch windows with", "Add Shift to go backwards", "alttab", "keys", "both", TRUE,
           "both", "Alt + Tab or Super + Tab", "alt", "Only Alt + Tab", "super", "Only Super + Tab", NULL);
  ui_combo(b, "Alt + Tab", "How open windows are shown", "alttab", "style", "thumbnail", TRUE,
           "thumbnail", "Boxes with icon and name", "classic", "List", NULL);
  ui_combo(b, "Show Alt + Tab on", NULL, "alttab", "output", "focused", TRUE, "focused", "Current screen", "all", "All screens", NULL);
  ui_section(b, "Text and icons");
  ui_spin(b, "Window title bar height", "In pixels (default 30). Buttons, icons and text follow it", "appearance", "title_h", 30, 20, 48, TRUE);
  ui_theme_combo(b, "Icons", "appearance", "icon_theme", "Papirus-Dark", FALSE);
  const char *ec = g_getenv("XCURSOR_THEME");
  ui_theme_combo(b, "Mouse pointer", "appearance", "cursor_theme", ec ? ec : "default", TRUE);
  const char *es = g_getenv("XCURSOR_SIZE");
  ui_combo(b, "Pointer size", NULL, "appearance", "cursor_size", es ? es : "24", TRUE, "24", "Normal (24)", "32", "Large (32)", "48", "Extra large (48)", NULL);
  g_free(accent);
}
