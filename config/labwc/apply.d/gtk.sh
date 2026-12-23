# apps GTK: aspecto de Windows 10, color de acento, iconos y cursor. Lo carga apply.
# Tema propio "labwsex" en ~/.local/share/themes: el Adwaita oscuro de GTK con el acento encima (GTK3, por gsettings).
# No se tocan los archivos de GTK que escriben otros escritorios.
# Las apps con libadwaita (GTK4 de GNOME) no leen temas: para ellas va un @import en ~/.config/gtk-4.0/gtk.css,
# solo si ese archivo no existe o ya es nuestro (si lo escribio KDE u otro, se deja).

mix() { # el acento mezclado con blanco: $1 = cuanto blanco (0-100)
  r=$(printf %d "0x$(echo "$accent" | cut -c1-2)"); g=$(printf %d "0x$(echo "$accent" | cut -c3-4)"); b=$(printf %d "0x$(echo "$accent" | cut -c5-6)")
  printf '#%02x%02x%02x' $((r+(255-r)*$1/100)) $((g+(255-g)*$1/100)) $((b+(255-b)*$1/100))
}
css() { # plantilla -> archivo del tema, con los colores puestos; solo se reescribe si cambio
  sed -e "/^@WIN10@\$/{r $d/apply.d/win10.css" -e 'd;}' "$d/apply.d/$1" | sed "s/@ACCENT@/#$accent/g; s/@LIGHT@/$light/g; s/@HOVER@/$hover/g" > "$2.t"
  if cmp -s "$2.t" "$2"; then rm -f -- "$2.t"; else mv -- "$2.t" "$2"; fi
}
gtk_theme() {
  T=${XDG_DATA_HOME:-$HOME/.local/share}/themes/labwsex light=$(mix 35) hover=$(mix 12)
  mkdir -p "$T/gtk-3.0" "$T/gtk-4.0"
  css gtk3.css "$T/gtk-3.0/gtk.css"
  css gtk4.css "$T/gtk-4.0/gtk.css"
  css libadwaita.css "$T/accent.css"
  [ -f "$T/index.theme" ] || printf '[Desktop Entry]\nType=X-GNOME-Metatheme\nName=labwsex\n\n[X-GNOME-Metatheme]\nGtkTheme=labwsex\n' > "$T/index.theme"
  u=${XDG_CONFIG_HOME:-$HOME/.config}/gtk-4.0/gtk.css
  imp="@import url(\"file://$T/accent.css\"); /* labwsex: acento y aspecto de Windows 10 en apps libadwaita */"
  mkdir -p "${u%/*}"
  if [ ! -s "$u" ]; then echo "$imp" > "$u"
  elif ! grep -q 'labwsex' "$u"; then
    # @import va antes de cualquier regla: al final si el archivo solo trae @import (asi gana el nuestro), si no al principio
    if grep -qv '^[[:space:]]*\(@import\|$\)' "$u"; then { echo "$imp"; cat "$u"; } > "$u.t"; else { cat "$u"; echo; echo "$imp"; } > "$u.t"; fi
    mv -- "$u.t" "$u"
  fi
  # GTK3 toma el tema de gsettings (asi lo ve en Wayland); sin GTK_THEME, que a las apps con libadwaita les quita su estilo
  sed -i '/^GTK_THEME=\(Adwaita:dark\|labwsex\)$/d' "$env" 2>/dev/null
}

# lo de GTK que vive en la sesion y no en archivos
gtk_session() {
  if command -v gsettings >/dev/null; then
    gsettings set org.gnome.desktop.interface color-scheme prefer-dark 2>/dev/null
    # quitar y poner: si el tema ya era este pero sus archivos cambiaron, las apps abiertas tambien lo recargan
    [ "$1" = reload ] && gsettings set org.gnome.desktop.interface gtk-theme Adwaita 2>/dev/null
    gsettings set org.gnome.desktop.interface gtk-theme labwsex 2>/dev/null
  fi
}

# iconos y cursor: solo si no hay KDE (KDE comparte estos archivos y se deja como esta)
gtk_look() {
  command -v plasmashell >/dev/null && return
  for v in 3.0 4.0; do
    g=${XDG_CONFIG_HOME:-$HOME/.config}/gtk-$v/settings.ini
    mkdir -p "${g%/*}"; [ -f "$g" ] || echo '[Settings]' > "$g"
    setgtk() { if grep -q "^$1=" "$g"; then sed -i "s|^$1=.*|$1=$2|" "$g"; else sed -i "/^\[Settings\]/a $1=$2" "$g"; fi; }
    setgtk gtk-icon-theme-name "$icons"
    [ -n "$cursor" ] && setgtk gtk-cursor-theme-name "$cursor"
    setgtk gtk-cursor-theme-size "$csize"
  done
  if command -v gsettings >/dev/null; then
    gsettings set org.gnome.desktop.interface icon-theme "$icons" 2>/dev/null
    [ -n "$cursor" ] && gsettings set org.gnome.desktop.interface cursor-theme "$cursor" 2>/dev/null
    gsettings set org.gnome.desktop.interface cursor-size "$csize" 2>/dev/null
  fi
}
