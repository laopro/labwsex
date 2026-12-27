# ventanas: Alt+Tab, barra de titulo (alto, botones, texto, iconos) y Alt + arrastrar. Lo carga apply.

rc_windows() {
  # Alt+Tab: cuadros con icono y nombre de la app (thumbnail) o lista
  ats=$(val alttab style thumbnail); case $ats in classic|thumbnail) ;; *) ats=thumbnail ;; esac
  ato=$(val alttab output focused); case $ato in all|focused|cursor) ;; *) ato=focused ;; esac
  sed -i "s|<osd show=\"yes\"[^/]*/>|<osd show=\"yes\" style=\"$ats\" output=\"$ato\" thumbnailLabelFormat=\"%T\" />|" "$d/rc.xml"
  # letra del titulo, a juego con el alto
  sed -i '/<font place=/d' "$d/rc.xml"
  sed -i "s|^\( *<font><name>\([^<]*\)</name>.*</font>\)\$|\1\n    <font place=\"ActiveWindow\"><name>\2</name><size>$tpt</size></font>\n    <font place=\"InactiveWindow\"><name>\2</name><size>$tpt</size></font>|" "$d/rc.xml"
  # Alt + arrastrar mueve y cambia el tamano (apagado de fabrica). Con "solo Super + Tab", es Super + arrastrar
  if [ "$(val windows alt_drag false)" = true ]; then
    ap='<action name="Focus"/><action name="Raise"/>'; ad='<action name="Move"/>'; adc='<action name="ToggleMaximize"/>'; ar='<action name="Resize"/>'
  else
    ap='<action name="None"/>'; ad=$ap; adc=$ap; ar=$ap
  fi
  no='<action name="None"/>'
  [ "$(val alttab keys both)" = super ] && on=W off=A || on=A off=W
  grep -q 'button="W-Left" action="DoubleClick"' "$d/rc.xml" ||
    sed -i 's|^\( *\)<mousebind button="A-Left" action="DoubleClick">.*|&\n\1<mousebind button="W-Left" action="DoubleClick"></mousebind>|' "$d/rc.xml"
  e=
  for b in "$on-Left Press $ap" "$on-Left Drag $ad" "$on-Left DoubleClick $adc" "$on-Right Press $ap" "$on-Right Drag $ar" \
           "$off-Left Press $no" "$off-Left Drag $no" "$off-Left DoubleClick $no" "$off-Right Press $no" "$off-Right Drag $no"; do
    k=${b%% <*} m="<mousebind button=\"${k% *}\" action=\"${k#* }\">"
    e="${e}s|$m.*|$m<${b#* <}</mousebind>|;"
  done
  sed -i "$e" "$d/rc.xml"
}
title_size() { # alto de la barra de titulo (Settings > Personalization) y lo que sale de el: ancho e icono de los botones, y letra
  th=$(val appearance title_h 30); case $th in ''|*[!0-9]*) th=30 ;; esac
  [ "$th" -lt 20 ] && th=20; [ "$th" -gt 48 ] && th=48
  tw=$((th*19/12)); is=$((th/3)); [ "$is" -lt 8 ] && is=8; tpt=$(((th*10+15)/30)); [ "$tpt" -lt 8 ] && tpt=8
}
theme_keys() { # themerc-override: cada linea cambia la que ya habia o se agrega al final
  t=$d/themerc-override
  [ -f "$t" ] || : > "$t"
  awk 'NR==FNR { k=$1; v[k]=$0; o[++n]=k; next } $1 in v { print v[$1]; delete v[$1]; next } { print } END { for (i=1; i<=n; i++) if (o[i] in v) print v[o[i]] }' - "$t" <<EOF > "$t.t" && mv "$t.t" "$t"
osd.window-switcher.style-thumbnail.width.max: 90%
osd.window-switcher.style-thumbnail.padding: 14
osd.window-switcher.style-thumbnail.item.width: 230
osd.window-switcher.style-thumbnail.item.height: 170
osd.window-switcher.style-thumbnail.item.padding: 10
osd.window-switcher.style-thumbnail.item.icon.size: 30
osd.window-switcher.style-thumbnail.item.active.bg.color: #3a3a3a
osd.window-switcher.style-thumbnail.item.active.border.color: #$accent
osd.window-switcher.style-thumbnail.item.active.border.width: 2
osd.window-switcher.style-classic.item.active.bg.color: #3a3a3a
osd.window-switcher.style-classic.item.active.border.color: #$accent
window.button.height: $th
window.button.width: $tw
EOF
}
title_buttons() { # iconos de los botones, dibujados al tamano que toca
  od=$HOME/.themes/Win/openbox-3
  [ -d "$od" ] || return
  # iconos xbm (1 bit) al tamano que toca: minimizar, maximizar, restaurar y cerrar
  awk -v s="$is" -v dir="$od" '
    function px(x,y){ if(x>=0&&x<s&&y>=0&&y<s) g[x,y]=1 }
    function rect(x0,y0,x1,y1,  x,y){ for(x=x0;x<=x1;x++){px(x,y0);px(x,y1)} for(y=y0;y<=y1;y++){px(x0,y);px(x1,y)} }
    function out(n,  x,y,b,v,bytes,w){ w=int((s+7)/8); f=dir "/" n ".xbm"
      printf "#define %s_width %d\n#define %s_height %d\nstatic unsigned char %s_bits[] = {\n  ", n,s,n,s,n > f
      for(y=0;y<s;y++) for(b=0;b<w;b++){ v=0; for(x=0;x<8;x++) if(g[b*8+x,y]) v+=2^x
        printf "0x%02x%s", v, (y==s-1&&b==w-1)?" };\n":", " > f }
      close(f); delete g }
    BEGIN{
      for(x=0;x<s;x++) px(x,int(s/2)); out("iconify")
      rect(0,0,s-1,s-1); out("max")
      q=s-3; rect(0,2,q,s-1); for(x=2;x<s;x++) px(x,0); for(y=0;y<=q;y++) px(s-1,y); for(x=q;x<s;x++) px(x,q); px(2,1); out("max_toggled")
      for(i=0;i<s;i++){ px(i,i); px(s-1-i,i) } out("close") }'
  # cerrar en rojo al pasar el raton (activa e inactiva)
  m=$((th/2)); a=$((tw/2-is/2)); z=$((tw/2+is/2)); y0=$((th/2-is/2)); y1=$((th/2+is/2))
  for n in active inactive; do
    printf '<svg xmlns="http://www.w3.org/2000/svg" width="%s" height="%s" viewBox="0 0 %s %s"><rect width="%s" height="%s" fill="#e81123"/><path d="M%s %sL%s %sM%s %sL%s %s" stroke="#fff" stroke-width="1.1" fill="none"/></svg>' \
      "$tw" "$th" "$tw" "$th" "$tw" "$th" "$a" "$y0" "$z" "$y1" "$z" "$y0" "$a" "$y1" > "$od/close_hover-$n.svg"
  done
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
