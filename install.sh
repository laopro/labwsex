#!/bin/sh
# labwsex installer
# Usage: sh install.sh [--minimal | --full] [--yes] [--no-packages] [--no-system]
#   --minimal   Install the desktop and Thunar (default)
#   --full      Also install a text editor, image viewer, media player, PDF and archive tools
#   --pixman    Enable software rendering
#   --update    Preserve settings and skip optional apps
#   --rollback  Restore the previous installation without changing system packages
set -u
cd "$(dirname "$0")" || exit 1
YES=0 PKGS=1 SYS=1 PIXMAN=0 UPD=0 MODE= ROLLBACK=0
for a in "$@"; do
  case $a in
    --yes|-y) YES=1 ;;
    --no-packages) PKGS=0 ;;
    --no-system) SYS=0 ;;
    --pixman) PIXMAN=1 ;;
    --full) MODE=full ;;
    --minimal) MODE=minimal ;;
    --update) UPD=1 YES=1 SYS=0 ;;
    --rollback) ROLLBACK=1 ;;
    -h|--help) sed -n '2,8p' "$0"; exit 0 ;;
    *) echo "Unknown option: $a. Try --help." >&2; exit 2 ;;
  esac
done
LOG="$HOME/labwc-ligero-install.log"
exec 3>&1; : > "$LOG"
say()  { printf '\033[1;34m==>\033[0m %s\n' "$*" >&3; echo "==> $*" >> "$LOG"; }
warn() { printf '\033[1;33m!!\033[0m %s\n' "$*" >&3; echo "!! $*" >> "$LOG"; WARNS="${WARNS:-}\n - $*"; }
die()  { printf '\033[1;31mERROR:\033[0m %s\nSee %s\n' "$*" "$LOG" >&3; echo "ERROR $*" >> "$LOG"; exit 1; }
run()  { echo "+ $*" >> "$LOG"; "$@" >> "$LOG" 2>&1; }
ask()  { [ $YES = 1 ] && return 0; printf '%s [Y/n] ' "$1" >&3; read -r r </dev/tty || return 1; case $r in ""|y|Y|yes|Yes) return 0 ;; *) return 1 ;; esac; }
[ "$(id -u)" = 0 ] && die "Run as your normal user. You will be prompted for authentication when needed."
CFG=${XDG_CONFIG_HOME:-$HOME/.config}
DATA=${XDG_DATA_HOME:-$HOME/.local/share}
if [ "$ROLLBACK" = 1 ]; then exec python3 -I system/deploy.py rollback; fi
if [ "$UPD" = 1 ]; then MODE=minimal; fi
if [ -z "$MODE" ] && [ "$YES" = 0 ] && [ "$PKGS" = 1 ] && [ -t 0 ]; then
  echo "Minimal includes the desktop and Thunar."
  echo "Full adds a text editor, image viewer, media player, PDF reader and archive tools."
  printf 'Installation [minimal/full, default minimal]: '
  read -r MODE || exit 1
  case "$MODE" in full|minimal|'') ;; *) die "Choose minimal or full." ;; esac
fi
MODE=${MODE:-minimal}
if [ "$PKGS" = 1 ] && [ "$UPD" = 0 ]; then
  ask "Install the $MODE desktop? On Arch this also performs a full system upgrade." || exit 1
fi
if command -v sudo >/dev/null; then SUDO=sudo; elif command -v doas >/dev/null; then SUDO=doas; else SUDO=; fi
# pedir la contrasena antes de tocar nada: 3 intentos; si falla, no se instala a medias
auth() {
  [ -n "${AUTH_OK:-}" ] && return 0
  i=0
  while [ $i -lt 3 ]; do
    i=$((i + 1))
    if [ "$SUDO" = sudo ]; then sudo -v </dev/tty && { AUTH_OK=1; return 0; }
    elif [ "$SUDO" = doas ]; then doas true </dev/tty && { AUTH_OK=1; return 0; }
    else AUTH_OK=1; return 0; fi   # con su se pregunta en cada orden
    [ $i -lt 3 ] && printf '\033[1;33m!!\033[0m Authentication failed. Try again (%s of 3)\n' $((i + 1)) >&3
  done
  die "Authentication failed. Run the installer again."
}
root() { auth; if [ -n "$SUDO" ]; then echo "+ $SUDO $*" >> "$LOG"; $SUDO "$@" </dev/tty 2>>"$LOG"; else su -c "$*" </dev/tty; fi; }

# ---------- paquetes ----------
CORE="labwc foot swaylock grim slurp wl-clipboard wlr-randr"
if [ $PKGS = 1 ]; then
  if command -v pacman >/dev/null; then
    PM=pacman
    LIST="$CORE cliphist wtype brightnessctl playerctl libnotify btop thunar tumbler ffmpegthumbnailer python
      networkmanager bluez bluez-utils pipewire wireplumber pavucontrol xdg-desktop-portal xdg-desktop-portal-wlr xdg-desktop-portal-gtk
      udisks2 gvfs polkit upower power-profiles-daemon papirus-icon-theme noto-fonts noto-fonts-emoji xdg-user-dirs
      base-devel pkgconf gtk3 libpulse json-glib wayland fcft pixman systemd-libs libxkbcommon pam libjpeg-turbo libpng wayland-protocols"
    # pipewire-pulse choca con pulseaudio: solo si no esta pulseaudio
    pacman -Qq pulseaudio >/dev/null 2>&1 || LIST="$LIST pipewire-pulse"
    got() { pacman -Qq "$1" >/dev/null 2>&1 || pacman -Qqg "$1" >/dev/null 2>&1; }
    have() { pacman -Si "$1" >/dev/null 2>&1 || pacman -Sg "$1" >/dev/null 2>&1; }
    # En Arch nunca se instala con "pacman -Sy" a medias (rompe el sistema y las actualizaciones):
    # primero las llaves de la propia distro y luego todo junto con -Syu.
    inst() {
      # al actualizar solo se agregan los paquetes que faltan: no se toca el resto del sistema
      [ $UPD = 1 ] && { root pacman -S --needed --noconfirm "$@"; return; }
      if [ -z "${KEYS_OK:-}" ]; then
        KEYS_OK=1; k=
        for p in archlinux-keyring cachyos-keyring endeavouros-keyring manjaro-keyring; do pacman -Qq "$p" >/dev/null 2>&1 && k="$k $p"; done
        say "Updating the system and distribution keyrings..."
        [ -n "$k" ] && { root pacman -Sy --needed --noconfirm $k || warn "Could not update keyrings:$k"; }
      fi
      root pacman -Syu --needed --noconfirm "$@"
    }
  elif command -v dnf >/dev/null; then
    PM=dnf
    LIST="$CORE cliphist wtype brightnessctl playerctl libnotify btop Thunar tumbler ffmpegthumbnailer python3
      NetworkManager-tui bluez pipewire-pulseaudio wireplumber pavucontrol xdg-desktop-portal xdg-desktop-portal-wlr xdg-desktop-portal-gtk
      udisks2 gvfs polkit upower power-profiles-daemon papirus-icon-theme google-noto-sans-fonts google-noto-color-emoji-fonts xdg-user-dirs
      gcc make pkgconf-pkg-config gtk3-devel pulseaudio-utils json-glib-devel wayland-devel fcft-devel pixman-devel systemd-devel libxkbcommon-devel zlib-devel pam-devel libjpeg-turbo-devel
      fontconfig-devel libpng-devel wayland-protocols-devel"
    got() { rpm -q --whatprovides "$1" >/dev/null 2>&1; }
    have() { dnf -q list "$1" >/dev/null 2>&1; }
    inst() { root dnf install -y "$@"; }
  elif command -v apt-get >/dev/null; then
    PM=apt
    LIST="labwc foot swaylock grim slurp wl-clipboard wlr-randr cliphist wtype brightnessctl playerctl libnotify-bin btop
      thunar tumbler ffmpegthumbnailer python3 network-manager bluez pipewire-pulse wireplumber pavucontrol xdg-desktop-portal xdg-desktop-portal-wlr
      xdg-desktop-portal-gtk udisks2 gvfs polkitd upower power-profiles-daemon papirus-icon-theme fonts-noto-core fonts-noto-color-emoji xdg-user-dirs
      build-essential pkg-config libgtk-3-dev qt6-gtk-platformtheme pulseaudio-utils libjson-glib-dev libwayland-dev libfcft-dev libpixman-1-dev libsystemd-dev libxkbcommon-dev zlib1g-dev libpam0g-dev libjpeg-dev libgtk-3-bin
      libfontconfig-dev libpng-dev wayland-protocols"
    got() { dpkg -s "$1" >/dev/null 2>&1; }
    [ $UPD = 1 ] || root apt-get update >/dev/null || die "Could not update the package index."
    have() { apt-cache show "$1" >/dev/null 2>&1; }
    inst() { root apt-get install -y --no-install-recommends "$@"; }
  else
    PM=none; warn "Unsupported package manager. Install $CORE and development libraries for GTK 3, JSON-GLib, Wayland, fcft, pixman and libsystemd."
  fi
  if [ "$PM" != none ]; then
    if [ "$MODE" = full ]; then
      LIST="$LIST l3afpad swayimg mpv zathura xarchiver zip 7zip"
      [ "$PM" = apt ] || LIST="$LIST zathura-pdf-mupdf"
    fi
    say "Checking $MODE packages..."
    OK= MISS=
    # al actualizar solo se instala lo que falte (sin pedir contrasena si no falta nada)
    [ $UPD = 1 ] && { n=; for p in $LIST; do got "$p" || n="$n $p"; done; LIST=$n; }
    for p in $LIST; do if have "$p"; then OK="$OK $p"; else MISS="$MISS $p"; fi; done
    [ -n "$MISS" ] && warn "Unavailable packages (skipped):$MISS"
    [ -n "$OK" ] && { say "Installing packages..."; auth; }
    # shellcheck disable=SC2086
    if [ -n "$OK" ] && ! inst $OK; then
      warn "Batch installation failed. Trying packages individually."
      for p in $OK; do inst "$p" >/dev/null 2>&1 || warn "Could not install $p"; done
    fi
  fi
fi
for p in labwc foot; do command -v $p >/dev/null || die "Missing required program: $p."; done
for p in cc make pkg-config wayland-scanner; do command -v $p >/dev/null || die "Missing build tool: $p."; done
pkg-config --exists gtk+-3.0 json-glib-1.0 wayland-client pixman-1 libsystemd xkbcommon zlib fontconfig libpng wayland-protocols || die "Missing development libraries (gtk3, json-glib, wayland, wayland-protocols, pixman, libpng, libsystemd)."
[ -f /usr/include/fcft/fcft.h ] || die "Install fcft and its development headers."
[ -f /usr/include/security/pam_appl.h ] || die "Install PAM development headers for the lock screen."
[ -f /usr/include/jpeglib.h ] || die "Install libjpeg development headers for JPEG wallpapers."

command -v python3 >/dev/null || die "Python 3 is required for installation and recovery."
say "Building and installing the desktop..."
TTY=0
if [ "$UPD" = 0 ] && [ "$SYS" = 1 ] && [ "$YES" = 0 ] && [ ! -e /etc/systemd/system/display-manager.service ]; then
  ask "Start labwc automatically on tty1?" && TTY=1
fi
python3 -I system/deploy.py install "$UPD" "$PIXMAN" "$TTY" || die "Installation failed. Check the error above."
# ---------- Thunar: Ctrl+Z compartido con el escritorio (Thunar solo carga complementos de su carpeta del sistema) ----------
for x in /usr/lib/thunarx-3 /usr/lib64/thunarx-3 /usr/lib/*/thunarx-3; do
  [ "$PKGS" = 1 ] && [ -d "$x" ] || continue
  cmp -s "$CFG/labwc/bin/labwsex-thunar.so" "$x/labwsex-thunar.so" && break
  say "Installing the Thunar extension (shared undo)..."
  root install -m 644 "$CFG/labwc/bin/labwsex-thunar.so" "$x/labwsex-thunar.so" || warn "Could not install the Thunar extension. Undo in Thunar stays separate from the desktop."
  break
done
# ---------- sistema ----------
if [ $SYS = 1 ]; then
  # red: activar NetworkManager solo si no hay otro gestor de red funcionando (si no, te quedarias sin internet)
  if ! systemctl is-active -q NetworkManager 2>/dev/null; then
    if systemctl is-active -q iwd 2>/dev/null || systemctl is-active -q systemd-networkd 2>/dev/null || systemctl is-active -q connman 2>/dev/null; then
      warn "Another network manager is active. The Wi-Fi panel requires NetworkManager."
    elif systemctl list-unit-files NetworkManager.service >/dev/null 2>&1; then root systemctl enable --now NetworkManager || true; fi
  fi
  for s in bluetooth upower power-profiles-daemon; do
    systemctl list-unit-files "$s.service" >/dev/null 2>&1 && ! systemctl is-enabled -q "$s" 2>/dev/null && { root systemctl enable --now "$s" || true; }
  done
fi
if [ "$SYS" = 1 ]; then
  systemctl --user daemon-reload 2>/dev/null || true
  command -v xdg-user-dirs-update >/dev/null && xdg-user-dirs-update || true
fi
if [ "$UPD" = 1 ]; then
  say "Update installed. If the taskbar did not reload, sign out and back in."
else
  say "Installation complete. Select labwc at login or run labwc from a TTY."
fi
if [ -n "${WARNS:-}" ]; then printf 'Warnings:%b\n' "$WARNS" >&3; fi
echo "Package log: $LOG" >&3
