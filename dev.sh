#!/bin/sh
# Trabajar en labwsex:
#   ./dev.sh build        compila en dist/bin (solo lo que cambio)
#   ./dev.sh test [NOMBRE...]   compila y corre las pruebas de tests/ a la vez, sin tocar tu escritorio
#   ./dev.sh asan [NOMBRE...]   lo mismo con detectores de errores de memoria (menus, session y desktop)
#   ./dev.sh looks [BIN]   fotos de cada pagina, panel y estilo de barra, antes (lo instalado, o BIN) y ahora: dice cuales cambiaron
#   ./dev.sh live         lo instala en tu escritorio como lo haria "labwsex update", conservando lo tuyo
#   ./dev.sh map          rehace el mapa de archivos de AGENTS.md
set -eu
cd "$(dirname "$0")"
OUT=$PWD/dist
build() { make -s -j"$(nproc)" -C src BIN="$OUT/bin" BUILD="$OUT/build"; }
run() { # run CARPETA_BIN CARPETA_BUILD PRUEBA...
  b=$1 o=$2; shift 2
  log=$(mktemp -d); trap 'rm -rf "$log"' EXIT
  for n in "$@"; do
    case $n in
      menus|stuck|desktop|tray) set -- dbus-run-session -- python3 "tests/$n.py" "$b" "$o" ;;
      focus) set -- python3 tests/focus.py "$b" "$o" ;;
      session|lock|power|bluetooth|shortcuts) set -- dbus-run-session -- python3 "tests/$n.py" "$b" ;;
      snap) set -- python3 tests/snap.py "$b" ;;
      files|startup|settings) set -- python3 "tests/$n.py" "$b/labwc-settings" ;;
      *) set -- python3 "tests/$n.py" ;;
    esac
    { if PATH="$b:$PATH" timeout 280 "$@" >"$log/$n" 2>&1; then echo "bien  $n"; else echo "FALLA $n"; tail -n 120 "$log/$n"; touch "$log/mal"; fi; } &
  done
  wait
  [ ! -e "$log/mal" ]
}
cmd=${1:-}; [ $# = 0 ] || shift
case $cmd in
  build) build ;;
  test) build; [ $# -gt 0 ] || set -- structure menus desktop stuck focus session lock power bluetooth settings shortcuts snap tray files startup packages update install; run "$OUT/bin" "$OUT/build" "$@" ;;
  asan)
    make -s -j"$(nproc)" -C src asan ASAN_DIR="$OUT/asan"
    # exitcode=1 al primer error; lo que GTK y fontconfig no sueltan al salir no cuenta
    export ASAN_OPTIONS=detect_leaks=0:abort_on_error=0:exitcode=99:log_path="$OUT/asan/informe" UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1:log_path="$OUT/asan/informe"
    rm -f "$OUT"/asan/informe.*
    [ $# -gt 0 ] || set -- menus session desktop
    r=0; run "$OUT/asan/bin" "$OUT/asan/build" "$@" || r=1
    for f in "$OUT"/asan/informe.*; do [ -e "$f" ] && { head -n 40 "$f"; r=1; }; done
    exit $r ;;
  looks) build; python3 tests/looks.py "${1:-${XDG_CONFIG_HOME:-$HOME/.config}/labwc/bin}" "$OUT/bin" "$OUT/looks" ;;
  live) # el mismo instalador que usa la gente: lo que falle aqui falla en las demas compus
    [ -n "${LABWC_PID:-}" ] || LABWC_PID=$(pgrep -u "$(id -u)" -x -o labwc || true)
    export LABWC_PID
    sh install.sh --update --no-packages --no-system ;;
  map) python3 tests/structure.py --write ;;
  *) sed -n 2,8p "$0" ;;
esac
