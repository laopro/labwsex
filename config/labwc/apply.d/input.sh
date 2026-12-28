# teclado, cursor, touchpad, raton y atajos propios. Lo carga apply.

setenv() { if grep -q "^$1=" "$env"; then sed -i "s|^$1=.*|$1=$2|" "$env"; else echo "$1=$2" >> "$env"; fi; }
env_input() { # environment: teclado y cursor
  layouts=$(val keyboard layouts "$(cur XKB_DEFAULT_LAYOUT)"); layouts=${layouts:-us}
  variants=$(val keyboard variants "$(cur XKB_DEFAULT_VARIANT)")
  o=$(cur XKB_DEFAULT_OPTIONS); o=${o%%,*}
  switch=$(val keyboard switch "${o:-grp:win_space_toggle}")
  setenv XKB_DEFAULT_LAYOUT "$layouts"
  setenv XKB_DEFAULT_VARIANT "$variants"
  case $layouts in *,*) setenv XKB_DEFAULT_OPTIONS "$switch,grp_led:scroll" ;; *) setenv XKB_DEFAULT_OPTIONS "" ;; esac
  [ -n "$cursor" ] && setenv XCURSOR_THEME "$cursor"
  setenv XCURSOR_SIZE "$csize"
}
rc_input() { # rc.xml: touchpad y raton
  tap=$(val touchpad tap true); nat=$(val touchpad natural_scroll true); speed=$(val touchpad speed 0)
  dwt=$(val touchpad disable_while_typing false)
  click=   # sin poner: el del aparato
  [ "$(val touchpad mac_clicks false)" = true ] && tap=false click='<clickMethod>clickfinger</clickMethod>'   # como Mac: solo apretando
  tscroll=$(val touchpad scroll 1.0); mspeed=$(val mouse speed "$speed")   # el raton tenia la misma velocidad que el touchpad
  [ "$(val mouse acceleration false)" = true ] && accel=adaptive || accel=flat   # sin aceleracion: mejor para jugar
  extra="<naturalScroll>$(yn "$(val mouse natural_scroll false)")</naturalScroll><leftHanded>$(yn "$(val mouse left_handed false)")</leftHanded>"
  extra=$extra"<scrollFactor>$(val mouse scroll 1.0)</scrollFactor>"
  sed -i '/<libinput>/,/<\/libinput>/c\
  <libinput>\
    <device category="touchpad"><tap>'"$(yn "$tap")"'</tap><naturalScroll>'"$(yn "$nat")"'</naturalScroll><pointerSpeed>'"$speed"'</pointerSpeed><disableWhileTyping>'"$(yn "$dwt")"'</disableWhileTyping>'"$click"'<scrollFactor>'"$tscroll"'</scrollFactor></device>\
    <device category="non-touch"><accelProfile>'"$accel"'</accelProfile><pointerSpeed>'"$mspeed"'</pointerSpeed>'"$extra"'</device>\
    <device category="default"><pointerSpeed>'"$mspeed"'</pointerSpeed><disableWhileTyping>'"$(yn "$dwt")"'</disableWhileTyping></device>\
  </libinput>' "$d/rc.xml"
  "$d/bin/labwc-settings" keys "$d" 2>/dev/null   # atajos propios (archivo "shortcuts") y mouses con ajustes propios
}
