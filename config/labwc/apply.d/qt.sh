# apps de Qt y KDE: con el complemento de KDE sus iconos salen del color que toca (sin el, KolourPaint los deja negros sobre negro).
# Si no esta instalado, el del portal, que al menos respeta el modo oscuro. Otro valor es de la persona y se respeta. Lo carga apply.
env_qt() {
  case $(cur QT_QPA_PLATFORMTHEME) in xdgdesktopportal | kde) ;; *) return ;; esac
  qt=xdgdesktopportal
  for f in /usr/lib/qt6/plugins /usr/lib64/qt6/plugins /usr/lib/*/qt6/plugins; do
    [ -e "$f/platformthemes/KDEPlasmaPlatformTheme6.so" ] && qt=kde
  done
  [ "$(cur QT_QPA_PLATFORMTHEME)" = $qt ] || setenv QT_QPA_PLATFORMTHEME $qt
}
