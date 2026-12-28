/* settings/pg_simple.c: paginas Keyboard & mouse, Shortcuts y Start menu */
#include "settings/settings.h"

void pg_keyboard_mouse(GtkWidget *b) {
  ui_section(b, "Keyboard");
  const char *el = g_getenv("XKB_DEFAULT_LAYOUT"), *ev = g_getenv("XKB_DEFAULT_VARIANT");
  languages(b, el && *el ? el : "us", ev ? ev : "");
  ui_combo(b, "Switch language with", NULL, "keyboard", "switch", "grp:win_space_toggle", TRUE, "grp:win_space_toggle", "Win + Space", "grp:alt_shift_toggle",
        "Alt + Shift", "grp:ctrl_shift_toggle", "Ctrl + Shift", "grp:caps_toggle", "Caps Lock", NULL);
  mouse_section(b);
}

void pg_start_menu(GtkWidget *b) {
  ui_section(b, "Start menu");
  ui_switch(b, "Most used apps first", "Apps you open more appear at the top", "start_menu", "most_used_first", TRUE, FALSE);
}
