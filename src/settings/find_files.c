/* settings/find_files.c: "labwc-settings --find": buscar archivos para el menu Inicio */
#include "settings/settings.h"

/* One bounded, breadth-first search. Never enumerate hidden or linked trees. */
int find_local(const char *term) {
  if (!g_utf8_validate(term, -1, NULL) || g_utf8_strlen(term, -1) < 2) return 0;
  g_autofree char *needle = g_utf8_casefold(term, -1);
  const char *home = g_get_home_dir();
  GQueue queue = G_QUEUE_INIT;
  g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  g_queue_push_tail(&queue, g_strdup(home));
  for (int i = 0; i < G_USER_N_DIRECTORIES; i++) {
    const char *dir = g_get_user_special_dir(i);
    if (dir && strcmp(dir, "/")) g_queue_push_tail(&queue, g_strdup(dir));
  }
  static const char *const common[] = {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"}; /* sin user-dirs.dirs */
  for (guint i = 0; i < G_N_ELEMENTS(common); i++) g_queue_push_tail(&queue, g_build_filename(home, common[i], NULL));
  gint64 end = g_get_monotonic_time() + 350000;
  int count = 0, budget = 16000, bytes = 0;
  while (!g_queue_is_empty(&queue) && budget > 0 && count < 48 && bytes < 6000 && g_get_monotonic_time() < end) {
    g_autofree char *dir = g_queue_pop_head(&queue);
    if (!g_hash_table_add(seen, g_strdup(dir)) || g_file_test(dir, G_FILE_TEST_IS_SYMLINK)) continue;
    g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
    if (!d) continue;
    const char *name;
    while (budget > 0 && count < 48 && bytes < 6000 && g_get_monotonic_time() < end && (name = g_dir_read_name(d))) {
      budget--;
      if (*name == '.' || !g_utf8_validate(name, -1, NULL)) continue;
      g_autofree char *path = g_build_filename(dir, name, NULL);
      if (strlen(path) > 1024 || strpbrk(path, "\n\r\t") || g_file_test(path, G_FILE_TEST_IS_SYMLINK)) continue;
      gboolean folder = g_file_test(path, G_FILE_TEST_IS_DIR);
      if (folder && queue.length < 1024 && strcmp(dir, home) && strcmp(name, "node_modules")) g_queue_push_tail(&queue, g_strdup(path));
      g_autofree char *fold = g_utf8_casefold(name, -1);
      if (strstr(fold, needle) && (folder || g_file_test(path, G_FILE_TEST_IS_REGULAR))) {
        bytes += printf("%c%s\n", folder ? 'D' : 'F', path);
        count++;
      }
    }
  }
  g_queue_clear_full(&queue, g_free);
  return 0;
}
