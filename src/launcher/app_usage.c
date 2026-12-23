/* launcher/app_usage.c: cuantas veces se abre cada app, y paginas de Settings que salen al buscar */
#include "launcher/launcher.h"

char *counts_path(void) {
  char *base = xdg_dir("XDG_CACHE_HOME", ".cache");
  char *dir = path_join(base, "labwc-shell");
  mkdir(dir, 0700);
  char *p = path_join(dir, "launch-counts");
  free(base); free(dir);
  return p;
}
/* paginas de Settings en la busqueda del menu Inicio: {nombre, pagina, otras palabras (tambien en espanol)} */
void load_settings(void) {
  static const char *const SET[][3] = {
      {"Settings", "Personalization", "configuracion ajustes opciones"},
      {"Accent color", "Personalization", "color acento tema theme apariencia personalizar"},
      {"Wallpaper", "Personalization", "fondo de pantalla background lock screen bloqueo"},
      {"Icons and mouse pointer", "Personalization", "iconos cursor puntero tema"},
      {"Window title bar and text size", "Personalization", "barra de titulo tamano letra fuente font ventanas"},
      {"Move windows with Alt", "Personalization", "mover ventanas arrastrar"},
      {"Desktop icons", "Personalization", "iconos del escritorio papelera recycle bin"},
      {"Taskbar", "Taskbar", "barra de tareas reloj clock bandeja tray bateria battery boton inicio"},
      {"Keyboard", "Keyboard & mouse", "teclado idioma language layout distribucion"},
      {"Mouse and touchpad", "Keyboard & mouse", "raton velocidad aceleracion scroll tap"},
      {"Keyboard shortcuts", "Shortcuts", "atajos de teclado teclas keybinds"},
      {"Start menu and Alt+Tab", "Start menu", "menu inicio cambiar de ventana"},
      {"Power and sleep", "Power", "energia suspender apagar pantalla bloquear bateria"},
      {"Display", "Display", "pantalla monitor resolucion escala scale refresh hz brillo"},
      {"Notifications", "Notifications", "notificaciones no molestar do not disturb"},
      {"Clipboard history", "Clipboard", "portapapeles historial copiar pegar"},
      {"Default apps", "Default apps", "aplicaciones predeterminadas por defecto navegador browser abrir con"},
      {"Printers", "Printers", "print queue impresoras cups"},
      {"Startup apps", "Startup apps", "login polkit inicio automatico"},
      {"Sound", "Sound", "speakers microphone audio volumen microfono"},
      {"Network", "Network", "wifi sign in red internet"},
      {"Updates and memory", "About", "actualizar version acerca de ram"},
  };
  for (size_t i = 0; i < sizeof SET / sizeof *SET; i++) {
    App *a = app_new();
    if (!a) return;
    char id[32], exec[128];
    snprintf(id, sizeof id, "cfg:%zu", i);
    snprintf(exec, sizeof exec, "\"$HOME\"/.config/labwc/bin/labwc-settings '%s'", SET[i][1]);
    *a = (App){.id = strdup(id), .name = strdup(SET[i][0]), .generic = strdup("Settings"), .exec = strdup(exec),
               .icon = strdup("preferences-system"), .keywords = strdup(SET[i][2]), .setting = true};
  }
}
void save_use(App *a) {
  a->uses++;
  char *cp = counts_path(), *tmp;
  if (asprintf(&tmp, "%s.tmp", cp) < 0) { free(cp); return; }
  FILE *f = fopen(tmp, "we");
  if (f) {
    for (int i = 0; i < L.napps; i++) if (L.apps[i].uses > 0) fprintf(f, "%d %s\n", L.apps[i].uses, L.apps[i].id);
    fclose(f);
    rename(tmp, cp);
  }
  free(tmp); free(cp);
}
