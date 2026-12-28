/* settings/pg_bluetooth.c: pagina Bluetooth: prenderlo y los aparatos emparejados. Las acciones las hace la barra (labwc-msg bt) */
#include "settings/settings.h"
#include "system/rfkill.h"

typedef struct { char *path, *name; gboolean paired, connected; } Dev;
static GDBusConnection *sys_bus(void) {
  static GDBusConnection *c;
  return c ? c : (c = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL));
}
static void dev_free(gpointer p) { Dev *d = p; g_free(d->path); g_free(d->name); g_free(d); }
/* los emparejados; on: -1 sin adaptador. state: todo junto, para saber si algo de esto cambio */
static GPtrArray *read_devices(int *on, GString *state) {
  GPtrArray *v = g_ptr_array_new_with_free_func(dev_free);
  GDBusConnection *c = sys_bus();
  g_autoptr(GVariant) r = c ? g_dbus_connection_call_sync(c, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
                                                          G_VARIANT_TYPE("(a{oa{sa{sv}}})"), 0, 2000, NULL, NULL) : NULL;
  *on = -1;
  if (r) {
    g_autoptr(GVariant) all = g_variant_get_child_value(r, 0);
    GVariantIter it;
    const char *path;
    GVariant *ifcs;
    g_variant_iter_init(&it, all);
    while (g_variant_iter_loop(&it, "{&o@a{sa{sv}}}", &path, &ifcs)) {
      g_autoptr(GVariant) ad = g_variant_lookup_value(ifcs, "org.bluez.Adapter1", NULL), dev = g_variant_lookup_value(ifcs, "org.bluez.Device1", NULL);
      gboolean yes = FALSE, bonded = FALSE;
      if (ad) { g_variant_lookup(ad, "Powered", "b", &yes); *on = MAX(*on, yes); }
      if (!dev) continue;
      Dev *d = g_new0(Dev, 1);
      d->path = g_strdup(path);
      if (!g_variant_lookup(dev, "Alias", "s", &d->name)) d->name = g_strdup("Unknown device");
      g_variant_lookup(dev, "Paired", "b", &d->paired);
      g_variant_lookup(dev, "Bonded", "b", &bonded);
      g_variant_lookup(dev, "Connected", "b", &d->connected);
      if (d->paired || bonded) g_ptr_array_add(v, d); else dev_free(d);
    }
  }
  g_string_printf(state, "%d", *on);
  for (guint i = 0; i < v->len; i++) { Dev *d = v->pdata[i]; g_string_append_printf(state, "\n%s %s %d", d->path, d->name, d->connected); }
  return v;
}

/* la pagina se rehace sola cuando BlueZ avisa de algo que se ve aqui */
static guint soon, watch;
static gboolean stale;
static char *shown;
static gboolean look(gpointer box) {
  int on;
  g_autoptr(GString) now = g_string_new(NULL);
  g_ptr_array_unref(read_devices(&on, now));
  soon = 0;
  if (g_strcmp0(now->str, shown)) page_refresh(box);
  return G_SOURCE_REMOVE;
}
static void changed(GDBusConnection *c, const char *who, const char *path, const char *ifc, const char *sig, GVariant *v, gpointer box) {
  if (!gtk_widget_get_mapped(box)) stale = TRUE; /* en otra pagina: se mira al volver */
  else if (!soon) soon = g_timeout_add(300, look, box);
}

static void seen_again(GtkWidget *box, gpointer u) { if (stale && !soon) soon = g_timeout_add(0, look, box); stale = FALSE; }

static gboolean give_up(gpointer b) { /* fallo: la barra ya dijo por que */
  gtk_button_set_label(b, g_object_get_data(b, "label"));
  gtk_widget_set_sensitive(b, TRUE);
  g_object_set_data(b, "wait", NULL);
  return G_SOURCE_REMOVE;
}
static void stop_waiting(GtkWidget *b, gpointer u) {
  guint id = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(b), "wait"));
  if (id) g_source_remove(id);
  g_object_set_data(G_OBJECT(b), "wait", NULL);
}
static void on_action(GtkButton *b, gpointer u) {
  g_autofree char *msg = g_build_filename(cfg_dir, "bin/labwc-msg", NULL);
  const char *v[] = {msg, "bt", g_object_get_data(G_OBJECT(b), "what"), g_object_get_data(G_OBJECT(b), "path"), NULL}, *busy = g_object_get_data(G_OBJECT(b), "busy");
  g_spawn_async(NULL, (char **)v, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
  if (!busy) return;
  gtk_button_set_label(b, busy);
  gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
  g_object_set_data(G_OBJECT(b), "wait", GUINT_TO_POINTER(g_timeout_add_seconds(20, give_up, b)));
}
static GtkWidget *action(const char *label, const char *what, const char *busy, const char *path) {
  GtkWidget *b = gtk_button_new_with_label(label);
  g_object_set_data(G_OBJECT(b), "label", (gpointer)label);
  g_object_set_data(G_OBJECT(b), "what", (gpointer)what);
  g_object_set_data(G_OBJECT(b), "busy", (gpointer)busy);
  g_object_set_data_full(G_OBJECT(b), "path", g_strdup(path), g_free);
  g_signal_connect(b, "clicked", G_CALLBACK(on_action), NULL);
  g_signal_connect(b, "destroy", G_CALLBACK(stop_waiting), NULL);
  return b;
}
void pg_bluetooth(GtkWidget *b) {
  int on;
  g_autoptr(GString) state = g_string_new(NULL);
  g_autoptr(GPtrArray) v = read_devices(&on, state);
  g_free(shown);
  shown = g_strdup(state->str);
  if (!watch && sys_bus()) {
    g_signal_connect(b, "map", G_CALLBACK(seen_again), NULL);
    watch = g_dbus_connection_signal_subscribe(sys_bus(), "org.bluez", NULL, NULL, NULL, NULL, 0, changed, b, NULL);
  }
  if (on < 0) { ui_text_row(b, "No Bluetooth adapter was found."); return; }
  ui_cmd_switch(b, "Bluetooth", NULL, on, BT_ON, BT_OFF, FALSE);
  if (!on) { ui_text_row(b, "Turn on Bluetooth to connect headphones, speakers, mice and other devices."); return; }
  ui_section(b, "Your devices");
  for (guint i = 0; i < v->len; i++) {
    Dev *d = v->pdata[i];
    ui_row(b, d->name, d->connected ? "Connected" : "Not connected",
        ui_hbox(d->connected ? action("Disconnect", "disconnect", "Disconnecting…", d->path) : action("Connect", "connect", "Connecting…", d->path),
            action("Remove device", "forget", "Removing…", d->path)));
  }
  if (!v->len) ui_text_row(b, "No devices yet.");
  ui_section(b, "Add a device");
  ui_row(b, "Find devices nearby", "Put the device in pairing mode first", action("Search", "add", NULL, NULL));
}
