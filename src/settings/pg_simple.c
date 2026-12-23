/* settings/pg_simple.c: paginas Keyboard & mouse, Shortcuts y Start menu */
#include "settings/settings.h"

void pg_keyboard_mouse(GtkWidget *b) {
  ui_section(b, "Keyboard");
  const char *el = g_getenv("XKB_DEFAULT_LAYOUT"), *ev = g_getenv("XKB_DEFAULT_VARIANT");
  languages(b, el && *el ? el : "us", ev ? ev : "");
  ui_combo(b, "Switch language with", NULL, "keyboard", "switch", "grp:win_space_toggle", TRUE, "grp:win_space_toggle", "Win + Space", "grp:alt_shift_toggle",
        "Alt + Shift", "grp:ctrl_shift_toggle", "Ctrl + Shift", "grp:caps_toggle", "Caps Lock", NULL);
  ui_section(b, "Mouse");
  ui_slider(b, "Pointer speed", NULL, "mouse", "speed", cfg_str("touchpad", "speed", "0"), -1, 1, 0.1);
  ui_switch(b, "Mouse acceleration", "Off is better for games: the pointer moves the same at any speed", "mouse", "acceleration", FALSE, TRUE);
  ui_section(b, "Touchpad");
  ui_switch(b, "Tap to click", NULL, "touchpad", "tap", TRUE, TRUE);
  ui_switch(b, "Natural scrolling", "Content moves with your fingers", "touchpad", "natural_scroll", TRUE, TRUE);
  ui_switch(b, "Turn off touchpad while typing", "Leave off to move and type at the same time (games)", "touchpad", "disable_while_typing", FALSE, TRUE);
  ui_slider(b, "Pointer speed", NULL, "touchpad", "speed", g_strdup("0"), -1, 1, 0.1);
  ui_slider(b, "Scrolling speed", "How far two fingers move the page", "touchpad", "scroll", g_strdup("1.0"), 0.2, 2, 0.1);
}

void pg_shortcuts(GtkWidget *b) {
  shortcuts_page(b);
}

void pg_start_menu(GtkWidget *b) {
  ui_section(b, "Start menu");
  ui_switch(b, "Most used apps first", "Apps you open more appear at the top", "start_menu", "most_used_first", TRUE, FALSE);
  ui_spin(b, "Apps shown", "Rows visible before scrolling", "start_menu", "rows", 14, 8, 24, FALSE);
  ui_spin(b, "Width", "App list, in pixels (default 320). Pinned tiles: drag the edge of the menu", "start_menu", "width", 320, 280, 900, FALSE);
  ui_section(b, "Alt + Tab");
  ui_combo(b, "Window switcher", NULL, "alttab", "style", "thumbnail", TRUE, "thumbnail", "Boxes with icon and name", "classic", "List", NULL);
  ui_combo(b, "Show on", NULL, "alttab", "output", "focused", TRUE, "focused", "Current screen", "all", "All screens", NULL);
}
