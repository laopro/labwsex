/* settings/pg_display.c: pagina Display */
#include "settings/settings.h"

static void monitor_widgets(Mon *m) { /* poner los combos sin disparar otro cambio */
  g_signal_handlers_block_matched(m->mc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  g_signal_handlers_block_matched(m->sc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->mc), m->mode);
  char s[G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd(s, sizeof s, "%g", m->scale);
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->sc), s);
  g_signal_handlers_unblock_matched(m->mc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
  g_signal_handlers_unblock_matched(m->sc, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, m);
}
static void monitor_done(Mon *m, gboolean keep) {
  if (revert_id) { g_source_remove(revert_id); revert_id = 0; }
  if (revert_dlg) { gtk_widget_destroy(revert_dlg); revert_dlg = NULL; }
  if (keep) {
    monitor_save(m);
    if (arr_area) { monitor_arrange(monitors->pdata[0]); layout_apply(); } /* cambio de tamano: volver a pegarlas */
  } else {
    monitor_set(m, m->old_mode, m->old_scale);
    g_free(m->mode); m->mode = g_strdup(m->old_mode); m->scale = m->old_scale;
  }
  g_free(m->old_mode); m->old_mode = NULL;
  monitor_widgets(m);
  if (arr_area) gtk_widget_queue_draw(arr_area);
}
static gboolean revert_tick(gpointer u) {
  if (--revert_left <= 0) { revert_id = 0; monitor_done(u, FALSE); return G_SOURCE_REMOVE; }
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(revert_dlg), "Going back to the previous settings in %d seconds.", revert_left);
  return G_SOURCE_CONTINUE;
}
static void revert_resp(GtkDialog *d, int r, Mon *m) { monitor_done(m, r == GTK_RESPONSE_ACCEPT); }
static void monitor_changed(GtkComboBox *c, Mon *m) {
  if (m->old_mode) return; /* ya hay una pregunta abierta */
  const char *mode = gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->mc)), *sc = gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->sc));
  if (!mode || !sc) return;
  double scale = g_ascii_strtod(sc, NULL);
  if (!strcmp(mode, m->mode) && scale == m->scale) return;
  m->old_mode = m->mode; m->old_scale = m->scale;
  m->mode = g_strdup(mode); m->scale = scale;
  if (!monitor_set(m, mode, scale)) {
    char *wh = g_strndup(mode, strcspn(mode, "@")); /* misma resolucion, la frecuencia que elija */
    if (!monitor_set(m, wh, scale)) { g_free(wh); monitor_done(m, FALSE); return; }
    g_free(m->mode); m->mode = wh;
  }
  /* como en Windows: si la pantalla se queda en negro, vuelve sola */
  revert_dlg = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(c))), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                      GTK_BUTTONS_NONE, "Keep these display settings?");
  gtk_dialog_add_buttons(GTK_DIALOG(revert_dlg), "Revert", GTK_RESPONSE_REJECT, "Keep changes", GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response(GTK_DIALOG(revert_dlg), GTK_RESPONSE_REJECT);
  revert_left = 16;
  revert_tick(m);
  g_signal_connect(revert_dlg, "response", G_CALLBACK(revert_resp), m);
  gtk_widget_show(revert_dlg);
  revert_id = g_timeout_add_seconds(1, revert_tick, m);
}
static void display_page(GtkWidget *box) {
  char *out = NULL;
  int st = -1;
  JsonParser *jp = json_parser_new();
  if (!g_spawn_command_line_sync("wlr-randr --json", &out, NULL, &st, NULL) || st != 0 || !json_parser_load_from_data(jp, out, -1, NULL) ||
      !json_parser_get_root(jp) || !JSON_NODE_HOLDS_ARRAY(json_parser_get_root(jp))) {
    char *wr = g_find_program_in_path("wlr-randr");
    GtkWidget *l = gtk_label_new(wr ? "Could not read the displays." : "Install wlr-randr to change the resolution.");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    g_free(wr); g_free(out); g_object_unref(jp);
    return;
  }
  monitors = g_ptr_array_new();
  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);
  JsonArray *a = json_node_get_array(json_parser_get_root(jp));
  for (guint i = 0; i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    if (!o || !json_object_get_boolean_member_with_default(o, "enabled", FALSE)) continue;
    Mon *m = g_new0(Mon, 1);
    m->name = g_strdup(json_object_get_string_member_with_default(o, "name", "?"));
    m->scale = json_object_get_double_member_with_default(o, "scale", 1);
    JsonObject *pos = json_object_has_member(o, "position") ? json_object_get_object_member(o, "position") : NULL;
    if (pos) { m->x = json_object_get_int_member_with_default(pos, "x", 0); m->y = json_object_get_int_member_with_default(pos, "y", 0); }
    const char *tr = json_object_get_string_member_with_default(o, "transform", "normal");
    m->turned = strstr(tr, "90") || strstr(tr, "270");
    const char *mk = json_object_get_string_member_with_default(o, "make", ""), *md = json_object_get_string_member_with_default(o, "model", "");
    char *title = *mk || *md ? g_strdup_printf("%s %s", mk, md) : g_strdup(m->name);
    ui_section(box, g_strstrip(title));
    g_free(title);
    m->mc = gtk_combo_box_text_new();
    JsonArray *ms = json_object_has_member(o, "modes") ? json_object_get_array_member(o, "modes") : NULL;
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint j = 0; ms && j < json_array_get_length(ms); j++) {
      JsonObject *x = json_array_get_object_element(ms, j);
      int w = json_object_get_int_member_with_default(x, "width", 0), h = json_object_get_int_member_with_default(x, "height", 0);
      double r = json_object_get_double_member_with_default(x, "refresh", 0);
      char rs[G_ASCII_DTOSTR_BUF_SIZE];
      char *id = g_strdup_printf("%dx%d@%s", w, h, g_ascii_formatd(rs, sizeof rs, "%.6f", r));
      if (!w || g_hash_table_contains(seen, id)) { g_free(id); continue; }
      gboolean pref = json_object_get_boolean_member_with_default(x, "preferred", FALSE);
      char *lab = r >= 1 ? g_strdup_printf("%d × %d, %.0f Hz%s", w, h, r, pref ? " (recommended)" : "")
                         : g_strdup_printf("%d × %d%s", w, h, pref ? " (recommended)" : ""); /* sin frecuencia conocida */
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->mc), id, lab);
      g_free(lab);
      if (json_object_get_boolean_member_with_default(x, "current", FALSE)) { g_free(m->mode); m->mode = g_strdup(id); }
      g_hash_table_add(seen, id);
    }
    g_hash_table_unref(seen);
    if (!m->mode) m->mode = g_strdup("");
    ui_row(box, "Resolution", m->name, m->mc);
    m->sc = gtk_combo_box_text_new();
    static const char *const SC[] = {"1", "100%", "1.25", "125%", "1.5", "150%", "1.75", "175%", "2", "200%", "2.5", "250%", "3", "300%", NULL};
    for (int k = 0; SC[k]; k += 2) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->sc), SC[k], SC[k + 1]);
    char s[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(s, sizeof s, "%g", m->scale);
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->sc), s)) {
      char *pc = g_strdup_printf("%.0f%%", m->scale * 100);
      gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->sc), s, pc);
      g_free(pc);
    }
    ui_row(box, "Scale", "Makes text, apps and the taskbar bigger", m->sc);
    monitor_widgets(m);
    g_signal_connect(m->mc, "changed", G_CALLBACK(monitor_changed), m);
    g_signal_connect(m->sc, "changed", G_CALLBACK(monitor_changed), m);
    g_ptr_array_add(monitors, m);
  }
  g_free(out);
  g_object_unref(jp);
  if (monitors->len > 1) arrange_section(top);
}

static void shot_folder(GtkButton *button, gpointer data) {
  GtkWidget *d = gtk_file_chooser_dialog_new("Screenshots", GTK_WINDOW(main_win), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "Cancel", GTK_RESPONSE_CANCEL,
                                             "Use default", GTK_RESPONSE_REJECT, "Select", GTK_RESPONSE_ACCEPT, NULL);
  g_autofree char *file = g_build_filename(cfg_dir, "screenshots-dir", NULL);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  g_autofree char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
  gtk_widget_destroy(d);
  if (r != GTK_RESPONSE_ACCEPT && r != GTK_RESPONSE_REJECT) return;
  if (r == GTK_RESPONSE_REJECT) g_clear_pointer(&dir, g_free);
  if (!g_file_set_contents(file, dir ? dir : "", -1, NULL)) {
    GtkWidget *msg =
        gtk_message_dialog_new(GTK_WINDOW(main_win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Could not save the screenshot folder.");
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
    return;
  }
  gtk_button_set_label(button, dir ? "Change folder" : "Default folder");
  gtk_widget_set_tooltip_text(GTK_WIDGET(button), dir ? dir : "Pictures/Screenshots");
}
void pg_display(GtkWidget *b) {
  ui_section(b, "Text size");
  ui_spin(b, "Desktop text", "Taskbar, menus and panels in pixels (default 13)", "appearance", "font_px", 13, 10, 20, FALSE);
  ui_spin(b, "Settings text", "In pixels. Reopen Settings to apply (default 14)", "appearance", "settings_px", 14, 11, 22, FALSE);
  ui_section(b, "Color");
  ui_switch(b, "Night light", "Warmer colors that are easier on the eyes at night", "display", "night_light", FALSE, FALSE);
  display_page(b);
  g_autofree char *file = g_build_filename(cfg_dir, "screenshots-dir", NULL), *dir = NULL;
  g_file_get_contents(file, &dir, NULL, NULL);
  GtkWidget *choose = ui_button(b, "Screenshots", "Print Screen and Win + Shift + S", "Choose folder", G_CALLBACK(shot_folder));
  gtk_widget_set_tooltip_text(choose, dir && *dir ? dir : "Pictures/Screenshots");
}
