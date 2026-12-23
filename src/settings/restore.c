/* settings/restore.c: "--restore-trash": sacar archivos de la Papelera a su sitio */
#include "settings/settings.h"

/* Run only on demand. Match both the original path and the file identity.
 * Never restore an older duplicate or replace a newly created destination. */
int restore_files(int argc, char **argv) {
  g_autofree char *root = g_build_filename(g_get_user_data_dir(), "Trash", NULL);
  g_autofree char *files = g_build_filename(root, "files", NULL);
  g_autoptr(GDir) dir = g_dir_open(files, 0, NULL);
  if (!dir) return 1;
  g_autoptr(GHashTable) wanted = g_hash_table_new(g_str_hash, g_str_equal);
  g_autoptr(GHashTable) ids = g_hash_table_new(g_str_hash, g_str_equal);
  for (int i = 2; i + 1 < argc; i += 2) {
    g_hash_table_insert(wanted, argv[i], argv[i + 1]);
    g_hash_table_add(ids, argv[i + 1]);
  }
  const char *name;
  while (g_hash_table_size(wanted) && (name = g_dir_read_name(dir))) {
    g_autofree char *src = g_build_filename(files, name, NULL);
    struct stat st;
    if (lstat(src, &st)) continue;
    char id[64];
    g_snprintf(id, sizeof id, "%llu-%llu", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    if (!g_hash_table_contains(ids, id)) continue;
    g_autofree char *base = g_strconcat(name, ".trashinfo", NULL);
    g_autofree char *info = g_build_filename(root, "info", base, NULL);
    g_autoptr(GKeyFile) key = g_key_file_new();
    if (!g_key_file_load_from_file(key, info, G_KEY_FILE_NONE, NULL)) continue;
    g_autofree char *encoded = g_key_file_get_value(key, "Trash Info", "Path", NULL);
    g_autofree char *path = encoded ? g_uri_unescape_string(encoded, NULL) : NULL;
    if (!path || g_strcmp0(id, g_hash_table_lookup(wanted, path))) continue;
    if (renameat2(AT_FDCWD, src, AT_FDCWD, path, RENAME_NOREPLACE) == 0) {
      g_unlink(info);
      g_hash_table_remove(wanted, path);
    }
  }
  return g_hash_table_size(wanted) != 0;
}

int confirm_empty(void) {
  GtkWidget *d = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
      GTK_BUTTONS_NONE, "Permanently delete all items in the Recycle Bin?");
  gtk_window_set_title(GTK_WINDOW(d), "Empty Recycle Bin");
  gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "This cannot be undone.");
  gtk_dialog_add_buttons(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL, "_Empty Recycle Bin", GTK_RESPONSE_ACCEPT, NULL);
  gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
  int answer = gtk_dialog_run(GTK_DIALOG(d));
  gtk_widget_destroy(d);
  if (answer != GTK_RESPONSE_ACCEPT) return 0;
  execlp("gio", "gio", "trash", "--empty", (char *)NULL);
  return 1;
}
