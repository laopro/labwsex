/* settings/pg_sound.c: pagina Sound */
#include "settings/settings.h"

static JsonArray *pa_list(const char *what) {
  g_autofree char *c = g_strdup_printf("pactl -f json list %s", what), *out = sh_out(c);
  g_autoptr(JsonParser) p = json_parser_new();
  if (!*out || !json_parser_load_from_data(p, out, -1, NULL)) return NULL;
  JsonNode *root = json_parser_get_root(p);
  return root && JSON_NODE_HOLDS_ARRAY(root) ? json_node_dup_array(root) : NULL;
}
static int pa_vol(JsonObject *o) { /* % del primer canal */
  JsonObject *v = json_object_has_member(o, "volume") ? json_object_get_object_member(o, "volume") : NULL;
  if (!v) return 0;
  GList *m = json_object_get_members(v);
  int pct = 0;
  if (m) {
    JsonObject *ch = json_object_get_object_member(v, m->data);
    if (ch && json_object_has_member(ch, "value_percent")) pct = atoi(json_object_get_string_member(ch, "value_percent"));
  }
  g_list_free(m);
  return pct;
}
static void on_pa_combo(GtkComboBox *c, gpointer what) {
  const char *id = gtk_combo_box_get_active_id(c);
  if (!id) return;
  char *q = g_shell_quote(id), *cmd = g_strdup_printf("pactl set-default-%s %s", (char *)what, q);
  sh_async(cmd, g_object_get_data(G_OBJECT(c), "box"));
  g_free(q); g_free(cmd);
}
/* el volumen se manda cuando el control se detiene un momento: no un pactl por cada pixel arrastrado */
static guint pa_t;
static GtkRange *pa_r;
static gboolean pa_send(gpointer u) {
  pa_t = 0;
  char *cmd = g_strdup_printf("pactl %s %d%%", (char *)g_object_get_data(G_OBJECT(pa_r), "t"), (int)gtk_range_get_value(pa_r));
  sh_async(cmd, NULL);
  g_free(cmd);
  return G_SOURCE_REMOVE;
}
static void pa_gone(GtkWidget *w, gpointer u) { if (pa_r == GTK_RANGE(w)) { if (pa_t) { g_source_remove(pa_t); pa_send(NULL); } pa_r = NULL; } }
static void on_pa_scale(GtkRange *r, gpointer u) {
  if (pa_t && pa_r != r) { g_source_remove(pa_t); pa_send(NULL); } /* otro control: mandar el anterior ya */
  pa_r = r;
  if (pa_t) g_source_remove(pa_t);
  pa_t = g_timeout_add(80, pa_send, NULL);
}
static GtkWidget *vol_scale(int val, const char *target) {
  GtkWidget *s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);
  gtk_range_set_value(GTK_RANGE(s), val);
  gtk_scale_set_value_pos(GTK_SCALE(s), GTK_POS_LEFT);
  gtk_scale_set_digits(GTK_SCALE(s), 0);
  gtk_widget_set_size_request(s, 220, -1);
  g_object_set_data_full(G_OBJECT(s), "t", g_strdup(target), g_free);
  g_signal_connect(s, "value-changed", G_CALLBACK(on_pa_scale), NULL);
  g_signal_connect(s, "destroy", G_CALLBACK(pa_gone), NULL);
  return s;
}
static void pa_device(GtkWidget *b, gboolean output) {
  const char *what = output ? "sink" : "source";
  g_autoptr(JsonArray) a = pa_list(output ? "sinks" : "sources");
  g_autofree char *def = g_strstrip(sh_out(output ? "pactl get-default-sink" : "pactl get-default-source"));
  GtkWidget *c = NULL;
  int vol = -1, muted = -1;
  for (guint i = 0; a && i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    const char *name = json_object_get_string_member(o, "name"), *desc = json_object_get_string_member(o, "description");
    if (!name || g_str_has_suffix(name, ".monitor")) continue;
    if (!c) c = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(c), name, desc ? desc : name);
    if (!strcmp(name, def)) {
      vol = pa_vol(o);
      if (json_object_has_member(o, "mute")) muted = json_object_get_boolean_member(o, "mute");
    }
  }
  ui_section(b, output ? "Output" : "Input");
  if (!c) { ui_text_row(b, "No audio devices detected."); return; }
  gtk_combo_box_set_active_id(GTK_COMBO_BOX(c), def);
  g_object_set_data(G_OBJECT(c), "box", b);
  g_signal_connect(c, "changed", G_CALLBACK(on_pa_combo), (gpointer)what);
  ui_row(b, output ? "Choose your output device" : "Choose your input device", NULL, c);
  if (vol >= 0) {
    const char *target = output ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@";
    g_autofree char *cmd = g_strdup_printf("pactl set-%s-mute %s toggle", what, target);
    if (muted >= 0) ui_row(b, output ? "Speakers" : "Microphone", NULL,
                    ui_cmd_button(muted ? "Unmute" : "Mute", cmd, "Updating…", b));
    g_autofree char *t = g_strdup_printf("set-%s-volume %s", what, target);
    ui_row(b, output ? "Volume" : "Input volume", NULL, vol_scale(vol, t));
  }
}
void pg_sound(GtkWidget *b) {
  pa_device(b, TRUE);
  pa_device(b, FALSE);
  g_autoptr(JsonArray) a = pa_list("sink-inputs");
  ui_section(b, "App volume");
  for (guint i = 0; a && i < json_array_get_length(a); i++) {
    JsonObject *o = json_array_get_object_element(a, i);
    JsonObject *pr = json_object_has_member(o, "properties") ? json_object_get_object_member(o, "properties") : NULL;
    const char *app = pr && json_object_has_member(pr, "application.name") ? json_object_get_string_member(pr, "application.name") : "App";
    char *t = g_strdup_printf("set-sink-input-volume %" G_GINT64_FORMAT, json_object_get_int_member(o, "index"));
    ui_row(b, app, NULL, vol_scale(pa_vol(o), t));
    g_free(t);
  }
  if (!a || !json_array_get_length(a)) ui_text_row(b, "No apps are playing sound right now.");
  ui_section(b, "Related settings");
  g_autofree char *mixer = g_find_program_in_path("pavucontrol");
  if (mixer) ui_action(b, "More sound options", "Every device and app, profiles and ports", "Open", G_CALLBACK(run_sh), "pavucontrol");
  ui_action(b, "Update this page", "After plugging in headphones or opening an app", "Refresh", G_CALLBACK(page_refresh), b);
}
