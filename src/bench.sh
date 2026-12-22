#!/bin/sh
# Mide labwc-shell en una sesion de labwc aparte (headless, sin pantalla ni tocar la tuya).
# uso: sh bench.sh [binario]   (por defecto ../bin/labwc-shell)
# Saca: PSS, arranque, cambios de contexto y CPU en reposo y picos de memoria.
set -u
src=$(cd "$(dirname "$0")" && pwd)
bin=${1:-$src/../bin/labwc-shell}
cfg=${XDG_CONFIG_HOME:-$HOME/.config}/labwc
idle=${IDLE:-60}
hz=$(getconf CLK_TCK) || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/labwc-bench.XXXXXX") || exit 1
LPID=
trap '[ -z "$LPID" ] || kill "$LPID" 2>/dev/null; rm -rf "$T"' EXIT
trap 'exit 1' INT TERM
mkdir -p "$T/home/.config/labwc/bin" "$T/rt"
chmod 700 "$T/rt"
# copia de la configuracion; la sesion de prueba no escribe en la tuya
for f in "$cfg"/*; do case ${f##*/} in bin|src|state) ;; *) cp -r "$f" "$T/home/.config/labwc/" ;; esac; done
cp "$bin" "$T/home/.config/labwc/bin/labwc-shell"
msg=${bin%/*}/labwc-msg; [ -x "$msg" ] && cp "$msg" "$T/home/.config/labwc/bin/" # el vigilante
sed -i "s|$cfg|$T/home/.config/labwc|g; s|^XDG_CONFIG_HOME=.*|XDG_CONFIG_HOME=$T/home/.config|" \
  "$T/home/.config/labwc/rc.xml" "$T/home/.config/labwc/environment" 2>/dev/null
printf '%s\n' "$T/home/.config/labwc/bin/labwc-shell >/dev/null 2>&1 &" > "$T/home/.config/labwc/autostart"
export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_RUNTIME_DIR="$T/rt" XDG_CACHE_HOME="$T/home/.cache"
export XDG_DATA_HOME="$HOME/.local/share" XDG_STATE_HOME="$HOME/.local/state"
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$T/no-system-bus"
unset WAYLAND_DISPLAY DISPLAY LABWC_PID
if [ "${STRESS:-0}" -gt 0 ]; then
  mkdir -p "$HOME/Desktop"
  for i in $(seq 60); do printf 'invalid image' > "$HOME/Desktop/test $i.png"; done
  printf '[bar]\nheight=invalid\nwindow_thumbnails=false\n[desktop]\nshow_icons=true\n' > "$XDG_CONFIG_HOME/labwc/settings.ini"
fi
t0=$(date +%s%N)
WLR_BACKENDS=headless WLR_RENDERER=pixman labwc -C "$T/home/.config/labwc" >"$T/labwc.log" 2>&1 &
LPID=$!
export WAYLAND_DISPLAY=wayland-0
for i in $(seq 100); do
  [ -p "$T/rt/labwc-shell.fifo" ] && break
  kill -0 "$LPID" 2>/dev/null || break
  sleep 0.05
done
if [ ! -p "$T/rt/labwc-shell.fifo" ]; then
  echo "La sesión de prueba no arrancó" >&2
  tail -n 10 "$T/labwc.log" >&2
  exit 1
fi
t1=$(date +%s%N)
command -v wlr-randr >/dev/null && wlr-randr --output HEADLESS-1 --custom-mode 1920x1080 2>/dev/null
sleep 3
# el proceso que trabaja (el otro es el vigilante)
W=; V=
for p in $(pgrep -f "^(labwc-msg --watch )?$T/home/.config/labwc/bin/labwc-shell"); do
  if pgrep -P "$p" -f labwc-shell >/dev/null; then V=$p; else W=$p; fi
done
[ -n "$W" ] || { echo "labwc-shell no arranco"; exit 1; }
pss() { awk '/^Pss:/{print $2}' /proc/$1/smaps_rollup; }
hwm() { awk '/^VmHWM:/{print $2}' /proc/$1/status; }
ctx() { awk '/^voluntary_ctxt_switches|^nonvoluntary_ctxt_switches/{s+=$2} END{print s}' /proc/$1/status; }
cpu() { awk '{print $14+$15}' /proc/$1/stat; }
echo "arranque (hasta el fifo):     $(( (t1 - t0) / 1000000 )) ms"
echo "PSS trabajador:               $(pss "$W") kB"
[ -z "$V" ] || echo "PSS vigilante:                $(pss "$V") kB"
echo "RSS pico al arrancar:         $(hwm $W) kB"
c0=$(ctx $W); u0=$(cpu $W)
sleep "$idle"
c1=$(ctx $W); u1=$(cpu $W)
echo "reposo ${idle}s: cambios de contexto $((c1 - c0)), CPU $(( (u1 - u0) * 1000 / hz )) ms"
shell_pss=$(pss "$W")
watch_pss=0
[ -z "$V" ] || watch_pss=$(pss "$V")
labwc_pss=$(pss "$LPID" 2>/dev/null)
if [ -z "$labwc_pss" ] && [ -x /usr/local/sbin/labwc-pss ]; then
  labwc_pss=$(sudo -n /usr/local/sbin/labwc-pss 2>/dev/null | awk -v pid="$LPID" '$3 == pid && $4 == "PSS" {print $5}')
fi
if [ -z "$shell_pss" ] || [ -z "$watch_pss" ]; then
  echo "No se pudo medir la memoria de la sesión de prueba" >&2
  exit 1
fi
echo "PSS en reposo (shell + vigilante): $shell_pss + $watch_pss = $((shell_pss + watch_pss)) kB"
if [ -n "$labwc_pss" ]; then
  echo "PSS de labwc: $labwc_pss kB"
  echo "PSS total de esos procesos:   $((labwc_pss + shell_pss + watch_pss)) kB"
elif kill -0 "$LPID" 2>/dev/null; then
  echo "PSS de labwc no disponible. No se puede calcular el total de la sesión." >&2
else
  echo "El compositor de prueba terminó antes de tiempo" >&2
  exit 1
fi
peak() { # orden del fifo -> pico de memoria y lo que queda 5 s despues de cerrar
  echo 5 > /proc/$W/clear_refs 2>/dev/null
  b=$(pss $W)
  echo "$1" > "$T/rt/labwc-shell.fifo"; sleep 1.5
  h=$(hwm $W); o=$(pss $W)
  echo close > "$T/rt/labwc-shell.fifo"; sleep 5
  printf '%-14s antes %6s kB  abierto %6s kB  pico RSS %6s kB  despues %6s kB\n' "$1" "$b" "$o" "$h" "$(pss $W)"
}
if [ "${STRESS:-0}" -gt 0 ]; then
  for i in $(seq "$STRESS"); do
    for command in menu clip "pane cal" "pane notif"; do
      for action in "$command" close; do
        kill -0 "$W" 2>/dev/null || { echo "Worker failed during $command" >&2; exit 1; }
        timeout 2 sh -c 'echo "$1" > "$2"' sh "$action" "$T/rt/labwc-shell.fifo" || exit 1
        sleep 0.1
      done
    done
  done
  sleep 4
  kill -0 "$W" || exit 1
  echo "Stress cycles $STRESS, worker PSS $(pss "$W") kB"
fi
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
  echo "bloqueo, 30 teclas:           CPU $(( (u1 - u0) * 1000 / hz )) ms"
fi
