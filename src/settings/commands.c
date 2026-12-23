/* settings/commands.c: correr comandos desde Settings sin trabar la ventana, y filas ligadas a un comando */
#include "settings/settings.h"

/* ---------- paginas que leen el sistema: Bluetooth, Sonido, Red, Fecha y hora ----------
 * Usan las herramientas de siempre (bluetoothctl, pactl, nmcli, timedatectl); al terminar una accion la pagina se vuelve a armar */
char *sh_out(const char *cmd) {
  char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL}, *out = NULL;
  if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL)) return g_strdup("");
  return out ? out : g_strdup("");
}
void page_refresh(GtkWidget *box) {
  void (*build)(GtkWidget *) = g_object_get_data(G_OBJECT(box), "rebuild");
  if (!build) return;
  GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
  for (GList *l = ch ? ch->next : NULL; l; l = l->next) gtk_widget_destroy(l->data); /* el primero es el titulo */
  g_list_free(ch);
  build(box);
  gtk_widget_show_all(box);
}

static void bg_done(GPid pid, gint st, gpointer box) { g_spawn_close_pid(pid); if (box) page_refresh(box); }
void sh_async(const char *cmd, GtkWidget *box) {
  char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL};
  GPid pid;
  if (g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, NULL))
    g_child_watch_add(pid, bg_done, box);
}
/* lo que necesita la contrasena de administrador: en una terminal (no hay agente de polkit en la sesion) */
void sh_admin(const char *cmd, GtkWidget *box) {
  char *inner = g_strdup_printf("echo 'Enter your password to change this setting'; echo; "
      "%s || { echo; echo 'Could not change it. Press Enter.'; read x; }", cmd);
  char *q = g_shell_quote(inner);
  char *full = g_strdup_printf("foot -T Administrator -W 70x8 sh -c %s", q);
  sh_async(full, box);
  g_free(inner); g_free(q); g_free(full);
}
static void on_cmd_btn(GtkButton *b, gpointer box) {
  const char *cmd = g_object_get_data(G_OBJECT(b), "cmd");
  gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
  const char *busy = g_object_get_data(G_OBJECT(b), "busy");
  if (busy) gtk_button_set_label(b, busy);
  sh_async(cmd, box);
}
GtkWidget *ui_cmd_button(const char *label, const char *cmd, const char *busy, GtkWidget *box) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_object_set_data_full(G_OBJECT(b), "cmd", g_strdup(cmd), g_free);
  if (busy) g_object_set_data(G_OBJECT(b), "busy", (gpointer)busy);
  g_signal_connect(b, "clicked", G_CALLBACK(on_cmd_btn), box);
  return b;
}
/* interruptor que corre un comando al cambiar */
static void on_cmd_switch(GObject *o, GParamSpec *p, gpointer box) {
  const char *on = g_object_get_data(o, "on"), *off = g_object_get_data(o, "off");
  gboolean admin = GPOINTER_TO_INT(g_object_get_data(o, "admin"));
  const char *c = gtk_switch_get_active(GTK_SWITCH(o)) ? on : off;
  if (admin) sh_admin(c, box); else sh_async(c, box);
}
GtkWidget *ui_cmd_switch(GtkWidget *box, const char *title, const char *sub, gboolean state, const char *on, const char *off, gboolean admin) {
  GtkWidget *s = gtk_switch_new(), *l = gtk_label_new(state ? "On" : "Off");
  gtk_switch_set_active(GTK_SWITCH(s), state);
  gtk_style_context_add_class(gtk_widget_get_style_context(l), "onoff");
  g_object_set_data_full(G_OBJECT(s), "on", g_strdup(on), g_free);
  g_object_set_data_full(G_OBJECT(s), "off", g_strdup(off), g_free);
  g_object_set_data(G_OBJECT(s), "admin", GINT_TO_POINTER(admin));
  g_signal_connect(s, "notify::active", G_CALLBACK(on_cmd_switch), box);
  g_signal_connect(s, "notify::active", G_CALLBACK(onoff_set), l);
  ui_row(box, title, sub, ui_hbox(l, s));
  return s;
}
