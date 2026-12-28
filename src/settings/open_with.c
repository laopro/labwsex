/* settings/open_with.c: "open-with TIPO ARCHIVO...": elegir con que app abrir (menu del escritorio) */
#include "settings/settings.h"

int open_with(const char *mime, char **files) { /* mime vacio: archivos de varios tipos */
  gboolean typed = *mime && strcmp(mime, "application/octet-stream");
  g_autofree char *name = g_path_get_basename(files[0]), *kind = typed ? g_content_type_get_description(mime) : NULL;
  g_autofree char *head = files[1] ? g_strdup("How do you want to open these files?") : g_strdup_printf("How do you want to open %s?", name);
  GtkWidget *d = gtk_dialog_new_with_buttons("Open with", NULL, 0, "Cancel", GTK_RESPONSE_CANCEL, "Open", GTK_RESPONSE_OK, NULL);
  GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d)), *title = gtk_label_new(head), *always = NULL;
  GtkWidget *list = gtk_app_chooser_widget_new(*mime ? mime : "application/octet-stream");
  g_object_set(title, "xalign", 0.0, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, NULL);
  g_object_set(list, "show-default", TRUE, "show-recommended", TRUE, "show-fallback", TRUE, "show-other", TRUE, "vexpand", TRUE, NULL);
  g_object_set(box, "margin", 12, "spacing", 10, NULL);
  gtk_container_add(GTK_CONTAINER(box), title);
  gtk_container_add(GTK_CONTAINER(box), list);
  if (typed) {
    g_autofree char *text = g_strdup_printf("Always use this app for this type of file (%s)", kind);
    gtk_container_add(GTK_CONTAINER(box), always = gtk_check_button_new_with_label(text));
    gtk_label_set_ellipsize(GTK_LABEL(gtk_bin_get_child(GTK_BIN(always))), PANGO_ELLIPSIZE_END);
  }
  gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
  g_signal_connect_swapped(list, "application-activated", G_CALLBACK(gtk_window_activate_default), d); /* doble clic */
  gtk_window_set_default_size(GTK_WINDOW(d), 440, 520);
  gtk_widget_show_all(d);
  int r = gtk_dialog_run(GTK_DIALOG(d));
  g_autoptr(GAppInfo) a = r == GTK_RESPONSE_OK ? gtk_app_chooser_get_app_info(GTK_APP_CHOOSER(list)) : NULL;
  if (a && always && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(always))) app_default_set(a, (const char *const[]){mime, NULL});
  gtk_widget_destroy(d);
  if (!a) return 0;
  GList *l = NULL;
  for (int i = 0; files[i]; i++) l = g_list_prepend(l, g_file_new_for_path(files[i]));
  l = g_list_reverse(l);
  g_autoptr(GError) e = NULL;
  if (!g_app_info_launch(a, l, G_APP_LAUNCH_CONTEXT(gdk_display_get_app_launch_context(gdk_display_get_default())), &e))
    ui_message(GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "The app could not be opened", e->message);
  g_list_free_full(l, g_object_unref);
  g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL); /* las apps que se abren por D-Bus: que salga antes de cerrar */
  if (bus) g_dbus_connection_flush_sync(bus, NULL, NULL);
  return 0;
}
