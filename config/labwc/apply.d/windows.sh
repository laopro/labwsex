# ventanas: Alt+Tab, barra de titulo (30 px con botones de 46, como Windows 10; sus iconos vienen en themes/) y Super + arrastrar. Lo carga apply.

rc_windows() {
  # Alt+Tab: cuadros con icono y nombre de la app (thumbnail) o lista
  ats=$(val alttab style thumbnail); case $ats in classic|thumbnail) ;; *) ats=thumbnail ;; esac
  ato=$(val alttab output focused); case $ato in all|focused|cursor) ;; *) ato=focused ;; esac
  sed -i "s|<osd show=\"yes\"[^/]*/>|<osd show=\"yes\" style=\"$ats\" output=\"$ato\" thumbnailLabelFormat=\"%T\" />|" "$d/rc.xml"
  # letra del titulo: 9 puntos, como Windows 10
  sed -i '/<font place=/d' "$d/rc.xml"
  sed -i "s|^\( *<font><name>\([^<]*\)</name>.*</font>\)\$|\1\n    <font place=\"ActiveWindow\"><name>\2</name><size>9</size></font>\n    <font place=\"InactiveWindow\"><name>\2</name><size>9</size></font>|" "$d/rc.xml"
  # Super + arrastrar mueve y cambia el tamano (apagado de fabrica; el ajuste se llama alt_drag porque antes era con Alt).
  # Alt nunca: juegos y programas como Blender usan Alt + clic
  if [ "$(val windows alt_drag false)" = true ]; then
    ap='<action name="Focus"/><action name="Raise"/>'; ad='<action name="Move"/>'; adc='<action name="ToggleMaximize"/>'; ar='<action name="Resize"/>'
  else
    ap='<action name="None"/>'; ad=$ap; adc=$ap; ar=$ap
  fi
  no='<action name="None"/>'
  grep -q 'button="W-Left" action="DoubleClick"' "$d/rc.xml" ||
    sed -i 's|^\( *\)<mousebind button="A-Left" action="DoubleClick">.*|&\n\1<mousebind button="W-Left" action="DoubleClick"></mousebind>|' "$d/rc.xml"
  e=
  for b in "W-Left Press $ap" "W-Left Drag $ad" "W-Left DoubleClick $adc" "W-Right Press $ap" "W-Right Drag $ar" \
           "A-Left Press $no" "A-Left Drag $no" "A-Left DoubleClick $no" "A-Right Press $no" "A-Right Drag $no"; do
    k=${b%% <*} m="<mousebind button=\"${k% *}\" action=\"${k#* }\">"
    e="${e}s|$m.*|$m<${b#* <}</mousebind>|;"
  done
  sed -i "$e" "$d/rc.xml"
}
theme_keys() { # themerc-override: cada linea cambia la que ya habia o se agrega al final
  t=$d/themerc-override
  [ -f "$t" ] || : > "$t"
  awk 'NR==FNR { k=$1; v[k]=$0; o[++n]=k; next } $1 in v { print v[$1]; delete v[$1]; next } { print } END { for (i=1; i<=n; i++) if (o[i] in v) print v[o[i]] }' - "$t" <<EOF > "$t.t" && mv "$t.t" "$t"
osd.window-switcher.style-thumbnail.width.max: 90%
osd.window-switcher.style-thumbnail.padding: 14
osd.window-switcher.style-thumbnail.item.width: 280
osd.window-switcher.style-thumbnail.item.height: 208
osd.window-switcher.style-thumbnail.item.padding: 4
osd.window-switcher.style-thumbnail.item.icon.size: 31
osd.window-switcher.style-thumbnail.item.active.bg.color: #1f1f1f
osd.window-switcher.style-thumbnail.item.active.border.color: #ffffff
osd.window-switcher.style-thumbnail.item.active.border.width: 2
osd.window-switcher.style-classic.item.active.bg.color: #3a3a3a
osd.window-switcher.style-classic.item.active.border.color: #$accent
window.button.height: 30
window.button.width: 46
EOF
}
# icono de cada ventana en la barra de titulo, un poco mas chico (labwc no deja elegirlo: ver title_icons en settings/title_icons.c).
# "Win" es el nombre del tema de ventanas; labwc busca sus iconos en el tema de iconos del mismo nombre. Solo se rehace
# si cambio el tema de iconos, se instalo o quito alguna app, o se actualizo labwsex.
title_icons() {
  D=${XDG_DATA_HOME:-$HOME/.local/share} ti=$D/icons/Win/index.theme
  if [ -f "$ti" ] && grep -qx "Comment=$icons" "$ti"; then
    old=
    [ "$d/bin/labwc-settings" -nt "$ti" ] && old=1
    for a in "$D/applications" /usr/share/applications /usr/local/share/applications "$D/flatpak/exports/share/applications" /var/lib/flatpak/exports/share/applications; do
      [ "$a" -nt "$ti" ] && old=1
    done
    [ -n "$old" ] || return 1
  elif [ -e "$ti" ] && ! grep -q '^Name=labwsex title bar' "$ti"; then return 1   # un tema ajeno con ese nombre: no tocarlo
  fi
  "$d/bin/labwc-settings" --title-icons "$D/icons/Win" "$icons" 2>/dev/null
}
