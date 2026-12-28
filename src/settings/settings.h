#pragma once
#define _GNU_SOURCE
#include <fcntl.h>
#include <gtk/gtk.h>
#include <gio/gdesktopappinfo.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <sys/stat.h>

/* cada control sabe su grupo, clave y si hace falta "apply" */
typedef struct { const char *group, *key; gboolean apply; } Key;
/* ---------- avisos ---------- */
/* ---------- pantallas (wlr-randr; se guarda en ~/.config/labwc/monitors, propio de cada compu) ---------- */
typedef struct {
  char *name, *mode, *old_mode; /* mode: "1920x1080@60.000000" */
  double scale, old_scale;
  GtkWidget *mc, *sc;
  int x, y; /* posicion en el escritorio, en pixeles logicos */
  gboolean turned; /* girada 90 o 270 grados */
} Mon;
typedef struct { char type, *key, *val; } Short;
typedef struct { char *key, *xml; } Base;

/* settings/save.c */
extern GKeyFile *cfg_file;
extern char *ini_path, *cfg_dir;
extern guint cfg_save_id;
extern gboolean cfg_need_apply;
gboolean cfg_open(GError **error);
gboolean cfg_repair(const char *why);
gboolean cfg_save(gpointer u);
void cfg_reload(void); /* lo que haya ahora en el archivo, mas lo que falte por guardar */
void cfg_changed(gboolean apply);
void cfg_set(const char *g, const char *k, const char *v, gboolean apply);
void cfg_set_int(const char *g, const char *k, int v);
char *cfg_str(const char *g, const char *k, const char *def);
gboolean cfg_bool(const char *g, const char *k, gboolean def);
int cfg_int(const char *g, const char *k, int def);
Key *cfg_key(const char *g, const char *k, gboolean apply);

/* settings/widgets.c */
void on_switch(GObject *o, GParamSpec *p, Key *k);
char *color_hex(const GdkRGBA *c);
void on_color(GtkColorButton *b, Key *k);
void ui_section(GtkWidget *box, const char *t);
void ui_row(GtkWidget *box, const char *title, const char *sub, GtkWidget *w);
void ui_item(GtkWidget *box, const char *title, const char *sub, GtkWidget *w);
void ui_slider(GtkWidget *b, const char *title, const char *sub, const char *g, const char *k, char *def, double lo, double hi, double step);
GtkWidget *ui_onoff(GtkWidget *s);
GtkWidget *ui_switch(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, gboolean def, gboolean apply);
GtkWidget *ui_entry(const char *g, const char *k, const char *def, const char *empty, int width);
void ui_spin(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, int def, int lo, int hi);
void combo_show(GtkWidget *c, const char *id);
void ui_combo(GtkWidget *box, const char *title, const char *sub, const char *g, const char *k, const char *def, gboolean apply, ...);
void ui_theme_combo(GtkWidget *box, const char *title, const char *g, const char *k, const char *def, gboolean cursors);
void run_sh(const char *cmd);
GtkWidget *ui_button(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb);
void ui_action(GtkWidget *box, const char *title, const char *sub, const char *label, GCallback cb, gpointer data);
int ui_message(GtkMessageType type, GtkButtonsType buttons, const char *text, const char *sub);
void open_uri(GtkWidget *button, gpointer uri);
GtkWidget *ui_hbox(GtkWidget *a, GtkWidget *b);
void ui_text_row(GtkWidget *box, const char *t);

/* settings/pictures.c */
void wallpaper_dialog(void);
int wallpaper_file(const char *path);
void wallpaper(GtkButton *b, gpointer u);
void on_dim(GtkRange *r, gpointer u);
void lock_bg(GtkButton *b, gpointer u);

/* settings/start_button.c */
void start_button(GtkWidget *b);

/* settings/pg_taskbar.c */
void pg_taskbar(GtkWidget *b);

/* settings/share_dialog.c */
void share_dialog(void);

/* settings/pg_power.c */
GDBusConnection *sys_bus(void);
void update_now(GtkButton *button, gpointer data);
void pg_power(GtkWidget *b);

/* settings/monitors.c */
extern GPtrArray *monitors;
gboolean monitor_set(Mon *m, const char *mode, double scale);
void monitor_save(Mon *m);
void monitor_lines(const char *file, const char *head, gboolean (*stale)(const char *line, const char *tag), const char *tag, const char *cmd);

/* settings/monitor_arrange.c */
extern GtkWidget *arr_area;
void monitor_arrange(Mon *base);
void layout_apply(void);
void arrange_section(GtkWidget *box);

/* settings/pg_display.c */
void pg_display(GtkWidget *b);

/* settings/pg_notifications.c */
void pg_notifications(GtkWidget *b);

/* settings/pg_clipboard.c */
void pg_clipboard(GtkWidget *b);

/* settings/open_with.c */
int open_with(const char *mime, char **files);

/* settings/pg_apps.c */
void app_default_set(GAppInfo *a, const char *const *types);
void pg_default_apps(GtkWidget *b);

/* settings/title_icons.c */
int title_icons(const char *dir, const char *theme);

/* settings/pg_system.c */
void pg_about(GtkWidget *b);

/* settings/theme.c */
void theme_load(void);

/* settings/pg_personalization.c */
void pg_personalization(GtkWidget *b);

/* settings/pg_simple.c */
void pg_keyboard_mouse(GtkWidget *b);
void pg_start_menu(GtkWidget *b);

/* settings/commands.c */
char *sh_out(const char *cmd);
void page_refresh(GtkWidget *box);
void sh_async(const char *cmd, GtkWidget *box);
void sh_admin(const char *cmd, GtkWidget *box);
GtkWidget *ui_cmd_button(const char *label, const char *cmd, const char *busy, GtkWidget *box);
void ui_cmd_switch(GtkWidget *box, const char *title, const char *sub, gboolean state, const char *on, const char *off, gboolean admin);

/* settings/pg_startup.c */
void start_session_apps(void);
void pg_startup(GtkWidget *b);

/* settings/pg_printers.c */
void pg_printers(GtkWidget *b);

/* settings/pg_bluetooth.c */
void pg_bluetooth(GtkWidget *b);

/* settings/pg_sound.c */
void pg_sound(GtkWidget *b);

/* settings/pg_network.c */
void pg_network(GtkWidget *b);

/* settings/pg_datetime.c */
void pg_datetime(GtkWidget *b);

/* settings/window.c */
extern GtkWidget *main_win;
extern GtkListBox *side;
extern GtkEntry *side_search;
extern char *search_query; /* lo escrito en el buscador (minusculas) */
void open_page(const char *name);
void side_sync(void);
void window_open(const char *page);
gboolean page_send(const char *name);
void welcome(void);

/* settings/mice.c */
char *mice_apply(const char *dir, char *rc);
void mouse_section(GtkWidget *b);

/* settings/home.c */
extern GtkEntry *home_search;
GtkWidget *home_build(void);

/* settings/icons.c */
GtkWidget *icon_image(const char *icon, int px);
GtkWidget *icon_label(const char *icon, const char *text, int px);

/* settings/search.c */
gboolean page_matches(GtkListBoxRow *row);
void home_typed(GtkEditable *e, gpointer u);
void search_changed(GtkSearchEntry *e, gpointer u);
gboolean find_setting(GtkWidget *win, GdkEventKey *event, gpointer search);

/* settings/restore.c */
int restore_files(int argc, char **argv);
int confirm_empty(void);

/* settings/find_files.c */
int find_local(const char *term);

/* settings/shortcuts.c */
extern GPtrArray *shortcuts, *base_shortcuts;
gboolean kb_same(const char *a, const char *b);
gboolean kb_valid(const char *k);
void short_add(char type, const char *key, const char *val);
int keys_apply(const char *dir);
GtkWidget *ui_small_button(const char *label, const char *tip, GCallback cb, gpointer data);
void pg_shortcuts(GtkWidget *box);

/* settings/shortcut_capture.c */
const char *base_name(const char *key);
char *kb_label(const char *k);
Short *short_default(const char *key);
const char *base_current(Base *b);
void default_set(const char *defkey, const char *newkey);
const char *key_user(const char *key, const void *skip, Base **bo, Short **so);
void key_free(const char *key, const void *skip);
const char *command_name(const char *command);
char *capture_dialog(GtkWidget *parent, const char *title, const void *skip, const char *key, char **command);
#define TASKBAR_KEYS "Taskbar"
typedef struct { const char *group, *key, *name; } KeyName;
extern const KeyName KEY_NAMES[];

/* settings/keyboard_languages.c */
void languages(GtkWidget *box, const char *layouts, const char *variants);
