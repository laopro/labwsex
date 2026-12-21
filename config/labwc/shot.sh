#!/bin/sh
# Captura como Win+Shift+S: arrastra un area, o haz clic en la pantalla para capturarla entera.
# Va al portapapeles (y por tanto al historial de Win+V) y se guarda en Pictures/Screenshots.
d=$(xdg-user-dir PICTURES 2>/dev/null || echo "$HOME/Pictures")/Screenshots
pref=${XDG_CONFIG_HOME:-$HOME/.config}/labwc/screenshots-dir
if [ -r "$pref" ]; then
  folder=$(cat "$pref")
  case "$folder" in /*) d=$folder ;; esac
fi
mkdir -p "$d" || exit 1
base="$d/Screenshot $(date '+%Y-%m-%d %H-%M-%S')"
f="$base.png"
i=1
while [ -e "$f" ] || [ -L "$f" ]; do f="$base ($i).png"; i=$((i+1)); done
if [ "$1" = done ]; then mv -f "$2" "$f" || exit 1 # recorte hecho por la barra
else
  # Win+Shift+S: el recortador propio de la barra (congela la pantalla); sin barra, slurp
  [ "$1" = area ] && pgrep -x labwc-shell >/dev/null && exec "${0%/*}/panel" snip
fi   # Impr Pant captura tal cual, con menus y paneles abiertos (como Windows)
if [ "$1" = area ]; then
  g=$(slurp -o -d -b 00000066 -c 0078d4ff -s 0078d422 -w 2) || exit 0
  grim -c -g "$g" "$f" || exit 1
elif [ "$1" != done ]; then grim -c "$f" || exit 1; fi
wl-copy -t image/png < "$f"   # sin aviso: va al portapapeles y a la carpeta
