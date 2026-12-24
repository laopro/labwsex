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
  [ "$1" = area ] && exec "${0%/*}/bin/labwc-msg" snip # Win+Shift+S: el recortador de la barra (congela la pantalla)
  grim -c "$f" || exit 1 # Impr Pant captura tal cual, con menus y paneles abiertos (como Windows)
fi
wl-copy -t image/png < "$f"   # sin aviso: va al portapapeles y a la carpeta
