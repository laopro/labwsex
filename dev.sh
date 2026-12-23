#!/bin/sh
# Trabajar en labwsex:
#   ./dev.sh build        compila en dist/bin (solo lo que cambio)
#   ./dev.sh test [NOMBRE...]   compila y corre las pruebas de tests/ a la vez, sin tocar tu escritorio
#   ./dev.sh asan [NOMBRE...]   lo mismo con detectores de errores de memoria (menus y session)
#   ./dev.sh live         compila y lo instala en tu escritorio, conservando tus rc.xml, menu.xml, environment y ajustes
#   ./dev.sh map          rehace el mapa de archivos de AGENTS.md
set -eu
cd "$(dirname "$0")"
OUT=$PWD/dist
CFG=${XDG_CONFIG_HOME:-$HOME/.config}/labwc
build() { make -s -j"$(nproc)" -C src BIN="$OUT/bin" BUILD="$OUT/build"; }
run() { # run CARPETA_BIN CARPETA_BUILD PRUEBA...
  b=$1 o=$2; shift 2
  log=$(mktemp -d); trap 'rm -rf "$log"' EXIT
  for n in "$@"; do
    case $n in
      menus) set -- dbus-run-session -- python3 tests/menus.py "$b" "$o" ;;
      session) set -- dbus-run-session -- python3 tests/session.py "$b" ;;
      files|startup) set -- python3 "tests/$n.py" "$b/labwc-settings" ;;
      *) set -- python3 "tests/$n.py" ;;
    esac
    { if PATH="$b:$PATH" timeout 280 "$@" >"$log/$n" 2>&1; then echo "bien  $n"; else echo "FALLA $n"; tail -n 25 "$log/$n"; touch "$log/mal"; fi; } &
  done
  wait
  [ ! -e "$log/mal" ]
}
cmd=${1:-}; [ $# = 0 ] || shift
case $cmd in
  build) build ;;
  test) build; [ $# -gt 0 ] || set -- structure menus session files startup packages update install; run "$OUT/bin" "$OUT/build" "$@" ;;
  asan)
    make -s -j"$(nproc)" -C src asan ASAN_DIR="$OUT/asan"
    # exitcode=1 al primer error; lo que GTK y fontconfig no sueltan al salir no cuenta
    export ASAN_OPTIONS=detect_leaks=0:abort_on_error=0:exitcode=99:log_path="$OUT/asan/informe" UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1:log_path="$OUT/asan/informe"
    rm -f "$OUT"/asan/informe.*
    [ $# -gt 0 ] || set -- menus session
    r=0; run "$OUT/asan/bin" "$OUT/asan/build" "$@" || r=1
    for f in "$OUT"/asan/informe.*; do [ -e "$f" ] && { head -n 40 "$f"; r=1; }; done
    exit $r ;;
  live)
    build
    mkdir -p "$CFG/bin" "$HOME/.local/bin"
    rm -rf "$CFG/src"; cp -r src "$CFG/src"
    for f in "$OUT"/bin/*; do cp "$f" "$CFG/bin/.nuevo"; mv "$CFG/bin/.nuevo" "$CFG/bin/${f##*/}"; done
    for f in config/labwc/*; do
      n=${f##*/}
      case $n in rc.xml|menu.xml|environment|themerc-override|wallpaper|autostart) [ -e "$CFG/$n" ] && continue ;; esac
      sed "s|@CFG@|$CFG|g; s|@HOME@|$HOME|g" "$f" > "$CFG/$n"
      [ ! -x "$f" ] || chmod +x "$CFG/$n"
    done
    cp bin/xfce4-mime-helper "$HOME/.local/bin/"
    [ -n "${LABWC_PID:-}" ] || LABWC_PID=$(pgrep -u "$(id -u)" -x -o labwc || true)
    export LABWC_PID
    "$CFG/apply"
    [ ! -p "${XDG_RUNTIME_DIR:-/nada}/labwc-shell.fifo" ] || "$CFG/bin/labwc-msg" reload-shell ;;
  map) python3 tests/structure.py --write ;;
  *) sed -n 2,7p "$0" ;;
esac
