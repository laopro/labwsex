/* settings/theme.c: estilo (CSS) y color de acento de Settings */
#include "settings/settings.h"

static const char *CSS = /* Configuracion de Windows 10 en modo oscuro: plano, sin tarjetas ni esquinas redondas */
    "window, .sidebar, stack{background:#1f1f1f;color:#fff}"
    "stacksidebar list{background:#171717;border-right:none}"
    "stacksidebar row{padding:11px 20px;color:#fff;border-radius:0}stacksidebar row:hover{background:#2b2b2b}"
    "stacksidebar row:selected{background:transparent;color:#fff;box-shadow:inset 4px 0 0 @accent}stacksidebar row:selected:hover{background:#2b2b2b}"
    ".title{font-size:28px;font-weight:300;margin-bottom:4px}"
    ".section{color:#fff;font-size:17px;font-weight:600;margin-top:18px}"
    ".row{background:transparent;border-radius:0;padding:6px 2px;margin:0}"
    ".dim{color:#9a9a9a;font-size:12px}"
    "button,combobox button,entry,spinbutton{border-radius:0;background:#333;color:#fff;border:2px solid transparent;box-shadow:none;background-image:none}"
    "button:hover,combobox button:hover{border-color:#858585}button:active{background:#666}"
    "entry{background:#1f1f1f;border-color:#999}entry:focus{border-color:@accent}"
    "switch{min-width:40px;min-height:16px;background:transparent;border:2px solid #ccc;border-radius:10px;box-shadow:none}"
    "switch slider{min-width:10px;min-height:10px;margin:1px 3px;background:#ccc;border:none;border-radius:5px;box-shadow:none}"
    "switch:checked{background:@accent;border-color:@accent}switch:checked slider{background:#fff}"
    "switch image{color:transparent}"
    "scale trough{min-height:2px;background:#999;border:none;border-radius:0}scale highlight{background:@accent;border:none;border-radius:0}"
    "scale slider{min-width:8px;min-height:22px;margin:-10px 0;background:@accent;border:none;border-radius:4px;box-shadow:none}"
    "scale slider:hover{background:#fff}"
    "button.suggested-action{background:@accent;color:#fff}"
    "check,radio{border-radius:0;border:2px solid #ccc;background:transparent}radio{border-radius:10px}"
    "check:checked,radio:checked{background:@accent;border-color:@accent;color:#fff}"
    "progressbar progress,levelbar block.filled{background:@accent;border-radius:0}"
    "menu,.menu,popover,popover.background{background:#2b2b2b;border:1px solid #7a7a7a;border-radius:0}"
    "menuitem{padding:4px 12px}menuitem:hover{background:#414141}"
    "treeview:selected,row:selected,iconview:selected,.view:selected,selection{background:@accent;color:#fff}"
    ".nav{background:#171717}.nav row{padding:10px 18px;color:#fff;border-radius:0;background:transparent}.nav row:hover{background:#2b2b2b}"
    ".nav row:selected{background:transparent;color:#fff;box-shadow:inset 4px 0 0 @accent}.nav row:selected:hover{background:#2b2b2b}"
    ".nav image{color:#fff}.nav list{background:transparent}.navhead{font-size:12px;font-weight:600;color:#9a9a9a;padding:14px 0 4px 0}"
    ".onoff{color:#fff;margin-right:4px}";

/* colores de acento tambien para las ventanas de GTK (selector de archivos, colores, lista de compartir pantalla) */
void theme_load(void) {
  char *accent = cfg_str("appearance", "accent", "#0078d4");
  char *css = g_strdup_printf("@define-color accent %s;@define-color theme_selected_bg_color %s;@define-color accent_bg_color %s;"
                              "@define-color selected_bg_color %s;%s", accent, accent, accent, accent, CSS);
  int text_px = CLAMP(cfg_int("appearance", "settings_px", 14), 11, 22);
  char *scaled = g_strdup_printf("%s window{font-size:%dpx} .dim,.navhead{font-size:%dpx}", css, text_px, MAX(11, text_px - 2));
  g_free(css); css = scaled;
  GtkCssProvider *pv = gtk_css_provider_new();
  gtk_css_provider_load_from_data(pv, css, -1, NULL);
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(pv), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(pv);
  g_free(css); g_free(accent);
}
