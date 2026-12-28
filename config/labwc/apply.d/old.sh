# rc.xml y menu.xml de versiones anteriores: son de cada persona, asi que se corrigen por partes. Lo carga apply.
ini_old() { # hasta diciembre de 2026 la barra media lo que se quisiera; ahora 40 px, o 30 con botones chicos
  grep -q '^height=' "$ini" 2>/dev/null || return
  awk '/^\[/{b=$0=="[bar]"} b && /^height=/{ if (substr($0,8)+0 < 36) print "small=true"; next } b && /^compact=/{next} {print}' "$ini" > "$ini.t" && chmod 600 "$ini.t" && mv "$ini.t" "$ini"
}
iff() { printf '<action name="If"><query %s/><then>%s</then><else>%s</else></action>' "$1" "$2" "$3"; }
snap() { printf '<action name="SnapToEdge" direction="%s"/>' "$1"; }
turn() { # ya en ese lado: a la pantalla de junto o, si no hay, al otro lado
  iff "tiled=\"up-$1\"" "$(snap "up-$2")" "$(iff "tiled=\"down-$1\"" "$(snap "down-$2")" \
    "$(iff "tiled=\"$1\"" "$(snap "$1")<action name=\"If\"><query tiled=\"$1\"/><then>$(snap "$2")</then></action>" "$(snap "$1")")")"
}
rc_old() {
  sed -i 's|<name>Noto Sans</name><size>10</size>|<name>Selawik</name><size>9</size>|; s|<name>Noto Sans</name>|<name>Selawik</name>|' "$d/rc.xml"
  # las teclas que usa la barra (labwc_do en system/labwc_actions.c)
  for k in 'XF86Launch9"><action name="Unfocus"/>' 'XF86Launch7"><action name="ToggleAlwaysOnTop"/>' 'XF86Launch5"><action name="ToggleKeybinds"/>' \
    "XF86PowerOff\"><action name=\"Execute\" command=\"$d/bin/labwc-msg powerkey\"/>"; do
    grep -q "key=\"${k%%\"*}\"" "$d/rc.xml" || sed -i "s|^\( *\)<keyboard>|&\n    <keybind key=\"$k</keybind>|" "$d/rc.xml"
  done
  # ordenes que pasaban por scripts, y Alt+F4 y Alt+Tab, que ahora pasan por la barra
  sed -i -E 's#/panel ([a-z])#/bin/labwc-msg \1#g; s#/osd ([a-z])#/bin/labwc-msg osd \1#g; s#key="W-C-A-Up"#key="XF86Launch8"#
  /XF86Launch6/!s#^( *)<keybind (key="[^"]*"[^>]*>)(<action name="ForEach"><query focused="yes"/><then><action name="Close"/></then><none><action name="Execute" command="([^"]*/bin/labwc-msg) shutdown"/>.*)#\1<keybind \2<action name="Execute" command="\4 close-window"/></keybind>\n\1<keybind key="XF86Launch6">\3#
  s#(key="(A-S-Tab|W-Tab)"[^>]*>)(<action name="(Previous|Next)Window"/>)#\1<action name="Execute" command="'"$d"'/bin/labwc-msg alttab"/>\3#' "$d/rc.xml"
  # Win+flechas, Win+M y los que faltaban (diciembre de 2026): solo donde siguen como venian
  sed -i -E '/key="W-Left"/{/direction="right"/!s#<else><action name="SnapToEdge" direction="left"/></else>#<else>'"$(turn left right)"'</else>#}
  /key="W-Right"/{/direction="left"/!s#<else><action name="SnapToEdge" direction="right"/></else>#<else>'"$(turn right left)"'</else>#}
  /key="W-m"/s#labwc-msg showdesk"#labwc-msg minimize-all"#' "$d/rc.xml"
  for k in "S-m restore-all" "Home only-active"; do
    grep -q "key=\"W-${k% *}\"" "$d/rc.xml" || sed -i "/key=\"W-m\"/a\\    <keybind key=\"W-${k% *}\"><action name=\"Execute\" command=\"$d/bin/labwc-msg ${k#* }\"/></keybind>" "$d/rc.xml"
  done
  grep -q 'key="W-S-Down"' "$d/rc.xml" || sed -i '/key="W-Down"/{p;s/W-Down/W-S-Down/}' "$d/rc.xml"
  grep -q 'key="W-S-Up"' "$d/rc.xml" || sed -i '/key="W-Down"/a\    <keybind key="W-S-Up">'"$(iff 'maximized="both"' '<action name="None"/>' "$(iff 'tiled="any"' '<action name="None"/>' '<action name="Maximize" direction="vertical"/>')")"'</keybind>' "$d/rc.xml"
  [ -f "$d/menu.xml" ] && sed -i -E 's#/panel ([a-z])#/bin/labwc-msg \1#g' "$d/menu.xml"
  grep -q '<windowSwitcher' "$d/rc.xml" || sed -i 's|</labwc_config>|  <windowSwitcher>\n    <osd show="yes" />\n  </windowSwitcher>\n</labwc_config>|' "$d/rc.xml"
}
