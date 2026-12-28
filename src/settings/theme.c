/* settings/theme.c: estilo (CSS) y color de acento de Settings */
#include "settings/settings.h"

static const char *CSS = /* Configuracion de Windows 10 en modo oscuro: plano, sin tarjetas ni esquinas redondas */
    "window, stack{background:#000;color:#fff}window{font-family:Selawik,\"Noto Sans\",sans-serif;font-size:14px}"
    ".title{font-family:\"Selawik Semilight\",Selawik,\"Noto Sans\",sans-serif;font-size:27px;font-weight:300;margin-bottom:4px}"
    ".section{color:#fff;font-size:20px;font-weight:400;margin-top:26px;margin-bottom:4px}"
    ".row{background:transparent;border-radius:0;padding:8px 0;margin:0}"
    ".dim{color:#999}"
    "button,combobox button,entry,spinbutton{min-height:24px;padding:2px 10px;"
    "border-radius:0;color:#fff;border:2px solid transparent;box-shadow:none;background-image:none}"
    "button{background:#333}button:hover{border-color:#858585}button:active{background:#666}"
    "entry,spinbutton,combobox button{background:transparent;border-color:#666}entry:hover,spinbutton:hover,combobox button:hover{border-color:#999}"
    "entry:focus{background:#fff;color:#000;border-color:@accent;caret-color:#000}"
    "spinbutton entry,spinbutton button{background:transparent;color:#fff;border:none}"
    "switch{min-width:40px;min-height:16px;background:transparent;border:2px solid #ccc;border-radius:10px;box-shadow:none}"
    "switch slider{min-width:10px;min-height:10px;margin:3px 7px 3px 3px;background:#ccc;border:none;border-radius:50%;box-shadow:none}"
    "switch:checked{background:@accent;border-color:@accent}switch:checked slider{margin:3px 3px 3px 7px;background:#fff}"
    "switch:disabled{border-color:#666}switch:disabled slider{background:#666}switch:disabled:checked{background:#333;border-color:#333}"
    "switch image{color:transparent}"
    "scale trough{min-height:2px;background:#666;border:none;border-radius:0}scale highlight{background:@accent;border:none;border-radius:0}"
    "scale slider{min-width:8px;min-height:24px;margin:-11px 0;background:@accent;border:none;border-radius:4px;box-shadow:none}"
    "scale slider:hover{background:#fff}"
    "button.suggested-action{background:@accent;color:#fff}button:disabled{background:#333;color:#7a7a7a}"
    "check,radio{border-radius:0;border:2px solid #ccc;background:transparent}radio{border-radius:10px}"
    "check:checked,radio:checked{background:@accent;border-color:@accent;color:#fff}"
    "progressbar progress,levelbar block.filled{background:@accent;border-radius:0}"
    "menu,.menu,popover,popover.background{background:#2b2b2b;border:1px solid #4c4c4c;border-radius:0}"
    "menuitem{padding:6px 12px}menuitem:hover{background:#414141}"
    "treeview:selected,row:selected,iconview:selected,.view:selected,selection{background:@accent;color:#fff}"
    ".nav,.nav list{background:#1f1f1f}.nav row{min-height:20px;padding:14px 17px;color:#fff;border-radius:0;background:transparent}"
    ".nav row:hover{background:#353535}"
    ".nav row:selected{color:#fff;background:linear-gradient(@accent,@accent) no-repeat left center/4px 24px}.nav row:selected:hover{background-color:#353535}"
    "button.home,button.tile{background:transparent;border:none}button.home{padding:12px 17px;margin-top:4px}"
    "button.home:hover{background:#353535}button.tile{padding:12px}button.tile:hover{background:#1f1f1f}"
    ".nav image{color:#fff}.navhead{font-weight:600;color:#fff;padding:6px 0 0 0}"
    ".keys{font-size:22px;padding:14px 0 6px 0}"
    ".onoff{color:#fff}";

/* colores de acento tambien para las ventanas de GTK (selector de archivos, colores, lista de compartir pantalla) */
void theme_load(void) {
  char *accent = cfg_str("appearance", "accent", "#0078d4");
  char *css = g_strdup_printf("@define-color accent %s;@define-color theme_selected_bg_color %s;@define-color accent_bg_color %s;"
                              "@define-color selected_bg_color %s;%s", accent, accent, accent, accent, CSS);
  GtkCssProvider *pv = gtk_css_provider_new();
  gtk_css_provider_load_from_data(pv, css, -1, NULL);
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(pv), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref(pv);
  g_free(css); g_free(accent);
}
