/* pane/language.c: panel de idioma del teclado */
#include "pane/pane.h"

/* dibujo propio de cada modo (dos pantallas: llena = se usa, contorno = apagada); el tema de iconos no los tiene */
/* nombre del idioma como lo muestra Windows: lo usan este panel y la pantalla de bloqueo */
void layout_info(int i, const char **abbr, const char **name, const char **keyboard) {
  static const char *const names[][4] = {
    {"US","ENG","English (United States)","US"}, {"GB","ENG","English (United Kingdom)","United Kingdom"},
    {"LA","ESP","Spanish (Latin America)","Latin American"}, {"ES","ESP","Spanish (Spain)","Spanish"},
    {"FR","FRA","French (France)","French"}, {"DE","DEU","German (Germany)","German"},
    {"IT","ITA","Italian (Italy)","Italian"}, {"PT","POR","Portuguese (Portugal)","Portuguese"},
    {"BR","POR","Portuguese (Brazil)","Brazilian"}, {"RU","РУС","Russian","Russian"}
  };
  const char *code = layout_code(i);
  *abbr = *name = *keyboard = code;
  for (size_t j = 0; code && j < sizeof names / sizeof *names; j++)
    if (!strcmp(code, names[j][0])) { *abbr = names[j][1]; *name = names[j][2]; *keyboard = names[j][3]; return; }
}
void language_rows(void) {
  for (int i = 0; layout_code(i); i++) {
    const char *code = layout_code(i), *abbr, *name, *keyboard;
    layout_info(i, &abbr, &name, &keyboard);
    Row *r = row_add(R_ITEM, i + 1, name, NULL);
    snprintf(r->icon, sizeof r->icon, "%s", abbr);
    snprintf(r->sub, sizeof r->sub, "%s keyboard", keyboard);
    r->on = !strcmp(code, bar_layout_name());
  }
  row_add(R_SEP, 0, NULL, NULL);
  row_add(R_LINK, 100, "Language preferences", NULL);
}
void language_act(Row *r, int part) {
  int id = r->id;
  pane_close();
  if (id == 100) open_settings("Keyboard & mouse");
  else layout_pick(id - 1);
}
