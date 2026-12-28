# labwsex: guia para agentes de IA

Escritorio parecido a Windows 10 sobre labwc (Wayland). Prioridad: **gastar lo minimo** (RAM en PSS, CPU en reposo, procesos), despues que
el codigo sea corto y claro. Todo el escritorio es **un solo proceso en C sin GTK** (`labwc-shell`, unos 3 MB). Settings es GTK3 y solo vive abierto.

## Como trabajar

1. Busca en el [mapa](#mapa) el archivo del tema y abre solo ese y la cabecera de su carpeta. Rara vez hacen falta mas de 2 o 3.
2. Arregla la causa donde nace. Nada de parches sobre parches: si algo ya existe, cambialo; si se repite, usa una tabla o una funcion.
3. `./dev.sh build` (segundos) y `./dev.sh test NOMBRE` con la prueba del tema; antes de entregar, `./dev.sh test` completo.
   Si tocaste memoria o ciclos de vida, `./dev.sh asan`. Si tocaste algo que se ve, `./dev.sh looks` antes de `live`: solo debe cambiar lo que querias.
4. `./dev.sh live` lo pone en el escritorio real. Mira `git diff` antes; commit y push solo si la persona lo pide.

## Carpetas

| Donde | Que |
|---|---|
| `src/CARPETA/*.c` | un tema por archivo; la primera linea dice para que sirve |
| `src/shell.h` | tipos comunes (`Surf`, `Output`, `Ctx`), colores `C_*`, y **todas** las funciones publicas ordenadas por archivo |
| `src/CARPETA/CARPETA.h` | tipos y funciones que solo usa esa carpeta, tambien por archivo |
| `src/core/settings.def` | todos los ajustes de la barra |
| `config/labwc/` | `rc.xml` (atajos y ventanas), `menu.xml`, `autostart` y `apply` (sh: pasa settings.ini a labwc; un tema por archivo en `apply.d/`) |
| `config/labwc/icons/` | respaldo del tema elegido y sus heredados, salvo `start-symbolic`, `pan-*-symbolic` y `object-select-symbolic`, siempre propios |
| `fonts/` | Selawik, la letra de la barra, los titulos y Settings. No se modifica (licencia OFL) |
| `system/deploy.py` | instalar, actualizar, deshacer y quitar. `install.sh` instala paquetes y lo llama |
| `tests/` | sesiones sin pantalla; `structure.py` comprueba esta guia |

Un `.c` nuevo se compila solo con crearlo en su carpeta. Las cabeceras comunes de C ya vienen en `shell.h`.

## Globales

`G` conexiones (Wayland, D-Bus, `G.ev`) y puntero · `S` ajustes · `P` panel abierto · `L` lanzador · `D` escritorio · `wins` ventanas ·
En Settings: `cfg_file`. Lo demas es `static` de su archivo.

## Recetas

**Ajuste nuevo.** 1) Una linea en `core/settings.def` crea `S.campo` y lo lee; el ultimo dato (`FX_*`) dice que rehacer al cambiar.
2) La fila en `settings/pg_*.c` con `ui_switch`, `ui_spin` o `ui_combo`, misma seccion, clave y valor de fabrica. El ultimo argumento en
TRUE corre `apply`: solo si cambia algo de labwc, y entonces se lee con `val` en el archivo de su tema de `config/labwc/apply.d/`:
`input.sh` teclado y raton, `windows.sh` Alt+Tab y barra de titulo, `bar.sh` espacio de la barra, `qt.sh` aspecto de las apps de Qt, `old.sh` arreglos a `rc.xml` viejos.

**Medidas.** Son las de Windows 10 al 100 % y no se ajustan: `BAR_H`, `WIN_TITLE`, `TEXT_PX`, `MENU_W` en `shell.h`; la barra de titulo, tambien en `apply.d/windows.sh` y `themes/Win`.
En Settings, `ui_row` pone el control debajo del nombre y `ui_item` a la derecha (elementos de una lista).

**Orden o atajo.** Una linea en `COMMANDS` (`core/commands.c`); el atajo en `config/labwc/rc.xml` con `labwc-msg ORDEN`. Para quien ya tiene
su `rc.xml`, `merge_rc` en `system/deploy.py` agrega lo nuevo y quita lo retirado.

**Panel de la barra.** `PANE_X` en `shell.h`, `pane/x.c` con `x_rows()` (llama `row_add`) y `x_act()`, una linea en `PANES` de `pane/pane.c` y
otra en `PANES` de `bar/bar.c` (boton y nombre).

**Icono de la barra.** `K_X` en `bar/bar.h`; dibujarlo en `bar/paint.c` (`bar_paint`), clic en `bar/input.c`, orden en `bar/order.c`. Si se puede
mandar a la cajita ^, una linea en `HIDEABLE` de `bar/status.c`.

**Menu.** Arreglo de `MItem` y `menu_show` (pegado a la barra) o `menu_show_at` (en un punto). Ejemplo: `status_menu` en `bar/status.c`.

**Opcion en el menu de un icono.** Una linea en `ACTIONS` de `desk/actions.c` (clase de archivo, texto y orden de sh). Una clase nueva (`K_*`) se reconoce en `desk/kinds.c`.

**Pagina de Settings.** `settings/pg_x.c`, prototipo en `settings/settings.h` y una linea en `PAGES` de `settings/window.c` (categoria, nombre, icono y palabras del buscador).

**Correr un programa.** `spawn` si no importa la salida, `capture` para leerla y `wait_child` para saber cuando termino. La barra nunca espera
a un programa: `run_out` es solo para procesos aparte. Una propiedad de D-Bus se cambia con `bus_set`, que tampoco espera.

**Archivos y D-Bus.** `read_in(G.cfg, "x")` y `line_of` leen; `save_cfg`, `save_text` o `save_begin`/`save_end` guardan sin dejar nada a medias. Lineas: `strsep`.
`bus_next` recorre un diccionario y salta lo que no se lea; `bus_str`, `bus_copy` y `bus_int` leen el valor. `bluez`/`bluez_set` hablan con BlueZ,
`toplevels_get` captura ventanas (`core/capture.c`), `exec_line` limpia un `Exec=`, `shm_buffer` crea un buffer. En Settings: `ui_message`, `ui_action`, `ui_entry`, `combo_show`.

**Ventana propia.** `surf_init`, llenar `paint`/`press`/`motion`, y `surf_flyout` (pegada a la barra: paneles, cajita ^), `surf_layer` o `surf_popup`. `paint` recibe coordenadas logicas; `Ctx`
aplica la escala. Tras cambiar algo, `surf_dirty` o `surf_dirty_rect`.

## Reglas

- En reposo no se hace nada: eventos (inotify, D-Bus, Wayland), no sondeos. Un temporizador vive solo mientras se necesita.
- Lo grande (iconos, listas, buffers, fuentes) se suelta al cerrar. Ningun proceso extra residente. Sin animaciones nuevas.
- Medir con PSS (`/proc/PID/smaps_rollup`), nunca sumando RSS.
- Lineas de 160 letras como mucho. Colores solo con `C_*`. Texto de la interfaz en ingles; comentarios en espanol sin acentos, y solo para el porque.
- Todo lo que venga de fuera (D-Bus, archivos, portapapeles) puede ser enorme o estar mal: acotarlo.
- Borrar archivos del usuario es siempre ir a la Papelera. Nunca pisar uno que ya existe.
- El aspecto de las apps es del usuario: labwsex no escribe nada de GTK (archivos, temas, gsettings) ni de KDE.
- Los cambios que note la gente van en `CHANGELOG.md`.

## Trampas ya conocidas

- El teclado se pide solo cuando algo lo usa (`kb_acquire`/`kb_release`). `key_dispatch` (`core/keyboard.c`) decide a quien va cada tecla.
- labwc no deja quitar el foco, maximizar, poner "siempre encima" ni cerrar la que tiene el foco desde fuera: `labwc_do` manda teclas XF86Launch5 a 9 atadas en `rc.xml`.
- Los protocolos estandar salen del paquete `wayland-protocols`; en `src/protocol/` solo van los de wlroots. PNG con libpng y JPEG con libjpeg: no copiar librerias al repo. Excepcion: `src/vendor/`
  (nanosvg). El de Arch y Debian estable (dic 2026) no entiende `<style>` y deja negros iconos de apps como Cachy-Update; `wlr-protocols` no existe en Debian.
- Un `surf_popup` retiene raton y teclado de todo el escritorio (ni rueda ni foco en las demas ventanas): solo para menus. Lo que se queda
  abierto es una capa con `flyout`, que se cierra sola al perder el teclado. Todo atajo de `rc.xml` que cambie de ventana llama antes a
  `labwc-msg alttab`, que cierra el menu. Alt+F4 pasa por la barra: primero cierra lo suyo. Lo vigila `tests/focus.py`.
- El espacio de la barra es un `<margin>` fijo en `rc.xml` (`margin_fixed` en `bar/bar.c`): asi reiniciarla no mueve las ventanas.
- Si la barra se cae, `labwc-msg --watch` la reabre. Codigo de salida 75 = reinicio pedido.
- Thunar solo carga complementos de `/usr/lib/thunarx-3`: `labwsex-thunar.so` se instala con root, y Thunar debe reiniciarse.
- Thunar y GLib no miran `settings.ini` para la terminal: buscan `xfce4-mime-helper` y `xdg-terminal-exec` en el PATH. Los de
  `config/labwc/helpers/` van primero (los ponen `main.c`, `files` y `autostart`) solo en la sesion de labwsex.
- Los `sd_bus_*` que esperan respuesta tienen un limite de 2 s (macros de `shell.h`). Dentro de un evento, mejor los `_async`.
- `Surf` va primero en las estructuras que lo contienen (`Item`, `Shot`): los eventos llegan con el puntero al `Surf`.
- El instalador corre `apply --stage` en una carpeta temporal: lo que `apply` escriba fuera de `~/.config/labwc` va en `--title-icons`,
  o en las demas compus no se aplica. Se prueba en `tests/install.py`.
- `rc.xml`, `menu.xml` y `environment` son de cada persona: se actualizan por partes, nunca se reemplazan.

## Mapa

<!-- mapa: ./dev.sh map -->
**src/bar/**
- `bar.c`: crear, quitar y refrescar la barra; reloj; atajos Win+N y abrir paneles; cambios de bateria y red (netlink); margen de rc.xml
- `battery.c`: bateria: icono, porcentaje, avisos de bateria baja y critica, ahorro de bateria (brillo y perfil)
- `brightness.c`: subir o bajar el brillo un paso (teclas y rueda sobre la bateria)
- `context_menus.c`: menus de clic derecho de Inicio (Win+X), de la barra vacia y de los iconos de la derecha; abrir Settings
- `groups.c`: agrupar ventanas de una misma app en un boton, y sus miniaturas al pasar el raton
- `input.c`: raton sobre la barra: clic, arrastrar botones, rueda, y arrastrar archivos encima
- `layouts.c`: idioma del teclado: lista, cual esta activo, cambiarlo, recordarlo entre sesiones y su menu
- `menu.c`: menus emergentes de toda la shell (menu_show, menu_show_at), con submenus y teclado
- `meters.c`: barritas de RAM, CPU, red, temperatura y GHz: lectura de /proc y /sys
- `network.c`: icono y texto de la red
- `order.c`: orden de los iconos de la derecha y arrastrarlos para cambiarlo
- `paint.c`: dibujo de la barra entera (bar_paint) y animacion de los botones
- `pins.c`: apps ancladas: archivo taskbar-pins, abrirlas, moverlas y su menu
- `preview.c`: globo con miniaturas en vivo de las ventanas (barra)
- `status.c`: iconos de sistema (red, volumen, Bluetooth y bateria): su imagen, mandarlos a la cajita ^ y el icono que sigue al raton
- `tooltip.c`: globos de la barra, como los de Windows: salen tras medio segundo sobre un icono, sin tomar el raton
- `tray.c`: bandeja del sistema (StatusNotifierItem), sus menus, y cuales van en la barra y en que orden
- `tray_box.c`: la cajita ^ de iconos ocultos, y arrastrar iconos entre ella y la barra como en Windows 10
- `volume.c`: volumen: icono, teclas y el indicador en pantalla
- `windows.c`: lista de ventanas abiertas (foreign-toplevel): eventos, activar, minimizar, menu del boton, mostrar escritorio, Win+Arriba, Alt+Tab

**src/core/**
- `bus.c`: leer valores y diccionarios de D-Bus
- `capture.c`: imagen de una ventana o pantalla, pedida al compositor sin procesos ni archivos: miniaturas de la barra y recortador
- `commands.c`: ordenes de fuera: "labwc-msg ORDEN" (atajos de rc.xml, menu.xml, apply, Thunar) llega por $XDG_RUNTIME_DIR/labwc-shell.fifo
- `conf.c`: leer y cambiar ~/.config/labwc/settings.ini. Los ajustes estan en core/settings.def
- `dnd_in.c`: recibir arrastres de archivos de otras apps y repartirlos a la barra o al escritorio
- `keyboard.c`: teclado de Wayland: pedirlo solo cuando algo lo usa, repeticion y a quien va cada tecla
- `loop.c`: bucle principal, reloj, soltar memoria tras 3 s quieto, y abortar si se traba
- `main.c`: arranque: conectar a Wayland y D-Bus e iniciar cada modulo; vigilante de caidas
- `pointer.c`: raton de Wayland: movimiento, clics, rueda con inercia y forma del puntero
- `process.c`: abrir programas (spawn*), leer su salida (capture sin esperar, run_out esperando) y saber cuando acaban
- `registry.c`: protocolos de Wayland disponibles y pantallas que entran y salen
- `surface.c`: superficies: buffers, repintar solo lo que cambio, capas, popups y tamanos
- `util.c`: rutas, leer y guardar archivos, reloj y temporizadores
- `watch_files.c`: vigilar settings.ini, el fondo y las apps predeterminadas (inotify)

**src/desk/**
- `actions.c`: lo que el menu de un icono ofrece segun el tipo de archivo (ACTIONS), y las acciones propias de Thunar (uca.xml)
- `desk.c`: escritorio: arranque, vigilar la carpeta, crear carpeta o archivo y ordenes "desk ..."
- `desk_menu.c`: menu de clic derecho del escritorio vacio (lee menu.xml)
- `dnd.c`: arrastrar iconos a otras apps y soltar archivos en el escritorio
- `files.c`: abrir, copiar y cortar los iconos seleccionados
- `grid.c`: cuadricula: que celda ocupa cada icono
- `item_menu.c`: menu de clic derecho de un icono. Que ofrece segun el archivo: actions.c, open_with.c y kinds.c
- `items.c`: cada icono: nombre, imagen, miniatura, dibujo, mostrarlo y quitarlo
- `keys.c`: teclado del escritorio: flechas, Enter, Supr, F2, Ctrl+C/X/V/Z/Y y escribir para buscar
- `kinds.c`: que es cada archivo: su tipo MIME y sus clases (carpeta, comprimido, imagen, programa...) para el menu
- `mouse.c`: raton del escritorio: clic, doble clic, arrastrar iconos y seleccionar con recuadro
- `open.c`: doble clic: abrir carpeta, app, enlace, programa o archivo
- `open_with.c`: "Open with": las apps que abren todos los archivos elegidos, la predeterminada primero
- `positions.c`: posiciones guardadas de los iconos (~/.config/labwc/desktop-icons)
- `rename.c`: cambiar nombre (F2): caja de texto y guardar
- `scan.c`: leer la carpeta Escritorio y crear o quitar iconos
- `sort.c`: "Sort by": nombre, tamano, tipo o fecha
- `trash.c`: mandar a la Papelera, vaciarla y saber si esta llena
- `undo.c`: deshacer y rehacer archivos: un solo historial para el Escritorio y Thunar

**src/draw/**
- `big_text.c`: letra de cualquier tamano (bloqueo, paneles, busqueda)
- `desktop_entry.c`: leer archivos .desktop y buscar el de una app
- `fonts.c`: elegir y cachear fuentes sin mantener fontconfig en memoria
- `icon_theme.c`: buscar iconos en el tema (icon_get) y su cache
- `images.c`: cargar SVG, PNG y JPG escalados; logo de Inicio
- `rects.c`: rectangulos, marcos, esquinas redondas e iconos ya cargados
- `text.c`: escribir y medir texto (text_draw, text_width, text_wrap)
- `thumbnails.c`: miniaturas de archivos (cache estandar ~/.cache/thumbnails)

**src/launcher/**
- `apps.c`: lista de apps instaladas, abrirlas y cuantas veces se abre cada una
- `clip_list.c`: ventana de Win+V: dibujo, raton y teclado (los datos, en clips.c)
- `clips.c`: historial del portapapeles (Win+V): leerlo, miniaturas, usar, borrar y fijar
- `launcher.c`: ventana del lanzador (Inicio, Win+V y el cuadro de apagar): abrir, cerrar y teclado
- `search.c`: busqueda de Inicio: que coincide (apps, paginas de Settings y archivos), en que orden y que hace cada una
- `search_view.c`: busqueda de Inicio: pestanas, resultados, vista previa y cuadro de texto (dibujo, raton y teclado)
- `shutdown.c`: cuadro "Apagar" de Alt+F4
- `start.c`: menu Inicio: abrir, medir y sus filas (apps, mosaicos y riel)
- `start_input.c`: raton y teclado del menu Inicio
- `start_paint.c`: dibujo del menu Inicio
- `start_pop.c`: menu chico dentro de Inicio: energia, usuario, y anclar o acciones de una app

**src/notify/**
- `history.c`: historial de avisos (guardado en ~/.cache) y No molestar
- `local.c`: avisos de la propia barra (notify_local, notify_urgent)
- `notify.c`: arranque de los avisos y ajustes que los cambian
- `osd.c`: indicador en pantalla de volumen y brillo
- `popups.c`: avisos emergentes: medir, dibujar, apilar y clics
- `service.c`: servicio org.freedesktop.Notifications (D-Bus)

**src/pane/**
- `battery.c`: panel de bateria: porcentaje, brillo y modo de energia
- `bluetooth.c`: panel de Bluetooth: la lista, buscar y los clics (lo demas, en system/bluetooth.c)
- `calendar.c`: panel del reloj: hora, mes y dias
- `input.c`: raton y teclado de todos los paneles
- `language.c`: panel de idioma del teclado
- `notifications.c`: Centro de actividades (avisos por app y cuadros de abajo) y No molestar
- `paint.c`: dibujo de todos los paneles (cada tipo de fila R_*)
- `pane.c`: base de los paneles: abrir, cerrar, filas (row_add) y tamano
- `project.c`: panel Proyectar (Win+P)
- `sound.c`: panel de sonido: volumen, salida y microfono (pactl)
- `wifi.c`: panel de Wi-Fi (NetworkManager): redes, contrasena y conectar

**src/screen/**
- `lock.c`: pantalla de bloqueo (ext-session-lock) con PAM
- `snip.c`: recortador de pantalla (Win+Shift+S): zona, ventana y pantalla
- `snip_find.c`: encontrar una ventana en la imagen de la pantalla: donde esta, que parte se ve, sin su sombra

**src/settings/**
- `commands.c`: correr comandos desde Settings sin trabar la ventana, y filas ligadas a un comando
- `find_files.c`: "labwc-settings --find": buscar archivos para el menu Inicio
- `home.c`: portada de Settings: buscador y una casilla por categoria, como Windows 10
- `icons.c`: iconos SVG de Settings con nanosvg
- `keyboard_languages.c`: lista de idiomas del teclado en Settings
- `main.c`: arranque de labwc-settings y sus modos sin ventana (--find, --title-icons, --restore-trash...)
- `mice.c`: ajustes del mouse y del touchpad; como XFCE, arriba se elige el aparato y abajo sale solo lo suyo
- `monitor_arrange.c`: acomodar las pantallas arrastrandolas
- `monitors.c`: leer y cambiar pantallas con wlr-randr
- `open_with.c`: "open-with TIPO ARCHIVO...": elegir con que app abrir (menu del escritorio)
- `pg_apps.c`: pagina Default apps (y la terminal)
- `pg_bluetooth.c`: pagina Bluetooth: prenderlo y los aparatos emparejados. Las acciones las hace la barra (labwc-msg bt)
- `pg_clipboard.c`: pagina Clipboard
- `pg_datetime.c`: pagina Date & time
- `pg_display.c`: pagina Display
- `pg_network.c`: pagina Network
- `pg_notifications.c`: pagina Notifications
- `pg_personalization.c`: pagina Personalization
- `pg_power.c`: pagina Power: pantalla, suspender, tapa, modo de energia y bateria
- `pg_printers.c`: pagina Printers
- `pg_simple.c`: paginas Keyboard & mouse y Start menu
- `pg_sound.c`: pagina Sound
- `pg_startup.c`: pagina Startup apps y abrirlas al iniciar sesion
- `pg_system.c`: pagina About: memoria, version, actualizar y restaurar
- `pg_taskbar.c`: pagina Taskbar
- `pictures.c`: elegir imagen de fondo y de bloqueo
- `restore.c`: "--restore-trash": sacar archivos de la Papelera a su sitio
- `save.c`: leer y guardar settings.ini (cfg_*); corre "apply" si hace falta
- `search.c`: buscador de Settings
- `share_dialog.c`: ventana "que compartir" (OBS, videollamadas)
- `shortcut_capture.c`: nombres de los atajos, y las ventanas para elegir teclas y app
- `shortcuts.c`: pagina de atajos: propios y de fabrica, escritos en rc.xml
- `start_button.c`: texto e icono del boton de Inicio
- `theme.c`: estilo (CSS) y color de acento de Settings
- `title_icons.c`: "--title-icons": iconos chicos para la barra de titulo de las ventanas
- `widgets.c`: filas de Settings: ui_switch, ui_combo, ui_spin, ui_slider, ui_button
- `window.c`: ventana de Settings: tabla de paginas (PAGES), barra lateral y cambio de pagina

**src/system/**
- `bluetooth.c`: Bluetooth (BlueZ): que hay y como esta, buscar, emparejar, conectar, olvidar, prenderlo y que el audio quede conectado
- `bt_agent.c`: el agente de Bluetooth: contesta a BlueZ al emparejar y muestra los codigos
- `clip_files.c`: copiar, cortar y pegar archivos; propiedades de un archivo
- `clipboard.c`: vigilar el portapapeles, guardarlo con cliphist y conservarlo al cerrar la app
- `idle.c`: inactividad: oscurecer, apagar pantallas, bloquear y suspender
- `inhibit.c`: no bloquear mientras algo se reproduce (ScreenSaver, portal, MPRIS)
- `labwc_actions.c`: teclado virtual: pedirle a labwc lo que solo hace desde un atajo (quitar foco, maximizar, siempre encima, cerrar) y pegar
- `lid.c`: que hacer al cerrar la tapa, si se eligio algo distinto de suspender (de eso ya se encarga systemd-logind)
- `logind.c`: pedirle cosas a systemd-logind: brillo e impedir que suspenda o apague
- `mount.c`: montar memorias USB solo (UDisks2) y su menu
- `night_light.c`: luz nocturna
- `one_shot.c`: buffer de imagen que se usa una vez y se suelta
- `power.c`: bloquear, suspender, hibernar, cerrar sesion, reiniciar y apagar (POWER, power_do), y el boton de encendido
- `power_mode.c`: modo de energia (power-profiles-daemon): uno con bateria y otro enchufada, y se vuelve solo al de cada caso
- `screens.c`: pantallas que se conectan y desconectan: aplicar su acomodo guardado
- `screens_power.c`: apagar y prender las pantallas
- `sleep.c`: bloquear antes de dormir y al pedirlo logind
- `wallpaper.c`: fondo de pantalla

**src/** (programas aparte)
- `msg.c`: labwc-msg, manda una orden a labwc-shell por su fifo (solo libc: cada tecla cuesta lo minimo)
- `thunar.c`: complemento de Thunar, Ctrl+Z y Ctrl+Y compartidos con el escritorio
<!-- fin del mapa -->
