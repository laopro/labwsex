/* thunar.c: complemento de Thunar, Ctrl+Z y Ctrl+Y compartidos con el escritorio */
/* labwsex-thunar.so: complemento para Thunar. Ctrl+Z y Ctrl+Y son los mismos en Thunar y en el Escritorio, como en Windows.
 * Thunar guarda su historial en privado; aqui solo se avisa a labwc-shell de cada operacion ("fm commit") y se le pasan
 * las teclas ("undo", "redo"). La barra lleva el orden (desk/undo.c) y, si lo ultimo fue de Thunar, le pide a el deshacerlo.
 * Sin la barra, Thunar sigue igual que siempre. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <gdk/gdkkeysyms.h>
#include <gtk/gtk.h>
#include <string.h>
#include <unistd.h>

static GObject *history;        /* el de Thunar (uno por proceso); se conoce en su primera operacion */
static __thread gboolean mine;  /* deshacer pedido por la barra: ella ya lo sabe */
static void (*old_notify)(GObject *, GParamSpec *);

static gboolean tell(const char *what) {
  char p[512], b[32];
  int n = g_snprintf(b, sizeof b, "%s\n", what);
  g_snprintf(p, sizeof p, "%s/labwc-shell.fifo", g_get_user_runtime_dir());
  int fd = open(p, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return FALSE;
  gboolean ok = write(fd, b, n) == n;
  close(fd);
  return ok;
}
static gboolean can(const char *prop) {
  gboolean v = FALSE;
  if (history) g_object_get(history, prop, &v, NULL);
  return v;
}
/* Thunar avisa "can-undo" y luego "can-redo" tras cada operacion (a veces desde otro hilo) */
static void on_notify(GObject *o, GParamSpec *p) {
  if (old_notify) old_notify(o, p);
  history = o;
  if (mine || strcmp(p->name, "can-redo")) return;
  tell(can("can-redo") ? "fm undone" : "fm commit"); /* con algo por rehacer: fue Edit > Undo del menu */
}
static GtkWindow *window(void) {
  GtkWindow *r = NULL;
  GList *l = gtk_window_list_toplevels();
  for (GList *i = l; i; i = i->next)
    if (!strcmp(G_OBJECT_TYPE_NAME(i->data), "ThunarWindow") && (!r || gtk_window_is_active(i->data))) r = i->data;
  g_list_free(l);
  return r;
}
static gboolean key_of(gboolean redo, GtkAccelKey *k) {
  return gtk_accel_map_lookup_entry(redo ? "<Actions>/ThunarActionManager/redo" : "<Actions>/ThunarActionManager/undo", k) && k->accel_key;
}
static gboolean run(gpointer redo) {
  GtkAccelKey k;
  GtkWindow *w = window();
  if (w && key_of(redo != NULL, &k)) {
    mine = TRUE;
    gtk_accel_groups_activate(G_OBJECT(w), k.accel_key, k.accel_mods);
    mine = FALSE;
  }
  return G_SOURCE_REMOVE;
}
static void call(GDBusConnection *c, const char *s, const char *o, const char *i, const char *m, GVariant *a, GDBusMethodInvocation *inv, gpointer u) {
  gboolean redo;
  GtkAccelKey k;
  g_variant_get(a, "(b)", &redo);
  gboolean ok = can(redo ? "can-redo" : "can-undo") && window() && key_of(redo, &k);
  g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", ok));
  if (ok) g_idle_add(run, GINT_TO_POINTER(redo)); /* despues de contestar: puede abrir una pregunta */
}
static const GDBusInterfaceVTable VT = {call, NULL, NULL, {0}};
static void on_bus(GDBusConnection *c, const char *name, gpointer u) {
  GDBusNodeInfo *n = g_dbus_node_info_new_for_xml(
      "<node><interface name='io.labwsex.Thunar'>"
      "<method name='Undo'><arg type='b' direction='in'/><arg type='b' direction='out'/></method></interface></node>", NULL);
  g_dbus_connection_register_object(c, "/io/labwsex/Thunar", n->interfaces[0], &VT, NULL, NULL, NULL);
  g_dbus_node_info_unref(n);
}
static gint on_key(GtkWidget *w, GdkEventKey *e, gpointer u) {
  if (e->type != GDK_KEY_PRESS) return FALSE;
  GtkWidget *top = gtk_widget_get_toplevel(w);
  if (strcmp(G_OBJECT_TYPE_NAME(top), "ThunarWindow")) return FALSE;
  GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(top));
  if (f && (GTK_IS_EDITABLE(f) || GTK_IS_TEXT_VIEW(f))) return FALSE; /* escribiendo un nombre: es del texto */
  guint m = e->state & gtk_accelerator_get_default_mod_mask(), k = gdk_keyval_to_lower(e->keyval);
  if (m == GDK_CONTROL_MASK && k == GDK_KEY_z) return tell("undo");
  if ((m == GDK_CONTROL_MASK && k == GDK_KEY_y) || (m == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && k == GDK_KEY_z)) return tell("redo");
  return FALSE;
}
static gboolean start(gpointer u) {
  static int tries;
  GType t = g_type_from_name("ThunarJobOperationHistory");
  if (!t) return ++tries < 50; /* Thunar lo crea al arrancar */
  GObjectClass *c = g_type_class_ref(t);
  old_notify = c->notify;
  c->notify = on_notify;
  gtk_key_snooper_install(on_key, NULL);
  g_bus_own_name(G_BUS_TYPE_SESSION, "io.labwsex.Thunar", G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, NULL, NULL, NULL, NULL);
  return G_SOURCE_REMOVE;
}
/* lo que Thunar busca en un complemento */
G_MODULE_EXPORT void thunar_extension_initialize(GTypeModule *m) {
  static gboolean once;
  Dl_info i;
  if (once) return;
  once = TRUE;
  if (dladdr((void *)start, &i)) dlopen(i.dli_fname, RTLD_NOW | RTLD_NODELETE); /* que no lo descargue */
  if (start(NULL)) g_timeout_add(100, start, NULL);
}
G_MODULE_EXPORT void thunar_extension_shutdown(void) {}
G_MODULE_EXPORT void thunar_extension_list_types(const GType **types, gint *n) { static const GType none[1]; *types = none; *n = 0; }
#ifdef TEST /* las pruebas lo cargan con GTK_MODULES, sin instalarlo */
G_MODULE_EXPORT void gtk_module_init(gint *c, gchar ***v) { thunar_extension_initialize(NULL); }
#endif
