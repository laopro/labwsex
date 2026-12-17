#!/bin/sh
# Mide labwc-shell en una sesion de labwc aparte (headless, sin pantalla ni tocar la tuya).
# uso: sh bench.sh [binario]   (por defecto ../bin/labwc-shell)
# Saca: memoria real (PSS), arranque, despertares y CPU en reposo, y el pico de memoria al abrir cosas.
set -u
src=$(cd "$(dirname "$0")" && pwd)
bin=${1:-$src/../bin/labwc-shell}
cfg=${XDG_CONFIG_HOME:-$HOME/.config}/labwc
idle=${IDLE:-60}
T=$(mktemp -d "${TMPDIR:-/tmp}/labwc-bench.XXXXXX")
trap 'kill $LPID 2>/dev/null; sleep 0.5; rm -rf "$T"' EXIT INT TERM
mkdir -p "$T/home/.config/labwc/bin" "$T/rt"
chmod 700 "$T/rt"
# copia de la configuracion; la sesion de prueba no escribe en la tuya
for f in "$cfg"/*; do case ${f##*/} in bin|src|state) ;; *) cp -r "$f" "$T/home/.config/labwc/" ;; esac; done
cp "$bin" "$T/home/.config/labwc/bin/labwc-shell"
sed -i "s|$cfg|$T/home/.config/labwc|g; s|^XDG_CONFIG_HOME=.*|XDG_CONFIG_HOME=$T/home/.config|" \
  "$T/home/.config/labwc/rc.xml" "$T/home/.config/labwc/environment" 2>/dev/null
printf '%s\n' "$T/home/.config/labwc/bin/labwc-shell >/dev/null 2>&1 &" > "$T/home/.config/labwc/autostart"
export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_RUNTIME_DIR="$T/rt" XDG_CACHE_HOME="$T/home/.cache"
unset WAYLAND_DISPLAY DISPLAY
t0=$(date +%s%N)
WLR_BACKENDS=headless WLR_RENDERER=pixman labwc -C "$T/home/.config/labwc" >/dev/null 2>&1 &
LPID=$!
export WAYLAND_DISPLAY=wayland-0
for i in $(seq 100); do [ -p "$T/rt/labwc-shell.fifo" ] && break; sleep 0.05; done
t1=$(date +%s%N)
command -v wlr-randr >/dev/null && wlr-randr --output HEADLESS-1 --custom-mode 1920x1080 2>/dev/null
sleep 3
# el proceso que trabaja (el otro es el vigilante)
W=; V=
for p in $(pgrep -f "^$T/home/.config/labwc/bin/labwc-shell"); do
  if pgrep -P "$p" -f labwc-shell >/dev/null; then V=$p; else W=$p; fi
done
[ -n "$W" ] || { echo "labwc-shell no arranco"; exit 1; }
pss() { awk '/^Pss:/{print $2}' /proc/$1/smaps_rollup; }
hwm() { awk '/^VmHWM:/{print $2}' /proc/$1/status; }
ctx() { awk '/^voluntary_ctxt_switches|^nonvoluntary_ctxt_switches/{s+=$2} END{print s}' /proc/$1/status; }
cpu() { awk '{print $14+$15}' /proc/$1/stat; }
echo "arranque (hasta el fifo):     $(( (t1 - t0) / 1000000 )) ms"
echo "PSS trabajador + vigilante:   $(pss $W) kB + $(pss ${V:-$W}) kB"
echo "RSS pico al arrancar:         $(hwm $W) kB"
c0=$(ctx $W); u0=$(cpu $W)
sleep "$idle"
c1=$(ctx $W); u1=$(cpu $W)
echo "reposo ${idle}s: despertares $((c1 - c0)), CPU $(( (u1 - u0) * 10 )) ms"
echo "PSS tras reposo:              $(pss $W) kB"
peak() { # orden del fifo -> pico de memoria y lo que queda 5 s despues de cerrar
  echo 5 > /proc/$W/clear_refs 2>/dev/null
  b=$(pss $W)
  echo "$1" > "$T/rt/labwc-shell.fifo"; sleep 1.5
  h=$(hwm $W); o=$(pss $W)
  echo close > "$T/rt/labwc-shell.fifo"; sleep 5
  printf '%-14s antes %6s kB  abierto %6s kB  pico RSS %6s kB  despues %6s kB\n' "$1" "$b" "$o" "$h" "$(pss $W)"
}
peak menu
peak clip
peak shutdown
peak "pane cal"
# la pantalla de bloqueo no se cierra con "close": se mide y se termina la sesion
echo 5 > /proc/$W/clear_refs 2>/dev/null
b=$(pss $W); echo lock > "$T/rt/labwc-shell.fifo"; sleep 2
printf '%-14s antes %6s kB  abierto %6s kB  pico RSS %6s kB\n' lock "$b" "$(pss $W)" "$(hwm $W)"
echo "binario: $(stat -c %s "$bin") bytes"
# escribir en la pantalla de bloqueo: CPU por tecla (cada tecla redibuja)
if command -v wtype >/dev/null; then
  wtype -s 300 -k Escape -s 300 a -s 300 -k BackSpace; sleep 0.5 # la primera "a" carga el teclado de wtype (no se cuenta)
  u0=$(cpu $W)
  wtype -d 60 aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa; sleep 1
  u1=$(cpu $W)
  echo "bloqueo, 30 teclas:           CPU $(( (u1 - u0) * 10 )) ms"
fi
