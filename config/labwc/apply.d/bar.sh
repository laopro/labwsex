# espacio de la barra: fijo en labwc, para que reiniciar la barra no mueva las ventanas (ver margin_fixed en bar/bar.c). Lo carga apply.
rc_bar() { # space=1 si cambio
  bh=$(val bar height 40); case $bh in ''|*[!0-9]*) bh=40 ;; esac
  [ "$bh" -lt 28 ] && bh=28; [ "$bh" -gt 64 ] && bh=64
  [ "$(val bar position bottom)" = top ] && side=top || side=bottom
  m="<margin $side=\"$bh\"/>"
  if [ "$(val bar all_displays true)" = false ]; then   # solo en la de la laptop; si no hay, lo aparta la barra
    m=
    for s in /sys/class/drm/card*-eDP-*/status /sys/class/drm/card*-LVDS-*/status /sys/class/drm/card*-DSI-*/status; do
      [ -f "$s" ] && [ "$(cat "$s")" = connected ] || continue
      o=${s%/status}; o=${o##*/}; m="<margin output=\"${o#card*-}\" $side=\"$bh\"/>"; break
    done
  fi
  old=$(grep '<!-- labwsex bar -->' "$d/rc.xml") new=${m:+  $m<!-- labwsex bar -->}
  space=
  if [ "$old" != "$new" ]; then
    space=1
    sed -i '/<!-- labwsex bar -->/d' "$d/rc.xml"
    [ -n "$new" ] && sed -i "s|^</labwc_config>|$new\n&|" "$d/rc.xml"
  fi
}
