# labwsex

A Windows 10-style desktop on top of **labwc** (Wayland), made for low-end computers.
The taskbar, desktop, notifications and lock screen share a C program. Settings runs on demand.
See the [changelog](CHANGELOG.md) and the measurement procedure below. Memory varies with
the compositor, wallpaper, display resolution and open applications.

![Settings](docs/settings.png)

| Start menu | Clipboard (Win+V) |
|---|---|
| ![Start menu](docs/start.png) | ![Clipboard](docs/clipboard.png) |

## Install

```sh
git clone https://github.com/laopro/labwsex
sh labwsex/install.sh          # asks before touching the system
```

Choose **Minimal** (default) for the desktop, Thunar and the core tools. **Full** adds a text
editor, image viewer, media player, PDF reader and archive tools. Use `--minimal` or `--full` to
choose explicitly. `--yes` defaults to minimal. Python 3 is used during installation and recovery.
Use `--no-packages --no-system` for a user-only install with dependencies already in place.

Then log out and pick **labwc**. If there is no login screen, the installer offers to start it when you
log in on tty1. You can delete the cloned folder afterwards.

## Update

```sh
labwsex update     # downloads what's new and applies it right away; your settings, wallpaper and keyboard stay
labwsex check      # only tells you if there is something new
labwsex version
labwsex diagnose   # local status report, no upload
labwsex rollback   # restore desktop files from the last deployment
```

Also in **Settings > About > Check for updates**.

Updates preserve settings, wallpaper, keyboard layout, display profiles and default apps.
Only missing core packages are requested. Optional apps removed after installation stay removed.
The installer builds changed sources in a temporary directory. It keeps edited configuration files
and writes incoming changes beside them as `NAME.labwc-new`. If you have edited managed source
files, back them up and merge them before updating. An unlocked session can reload its taskbar
without closing applications. Sign out and back in after migrating from an older shell.

Recovery files live in `$XDG_DATA_HOME/labwc-ligero` (normally `~/.local/share/labwc-ligero`).
`labwsex rollback` or `sh install.sh --rollback` restores the previous set of managed files.
On a first install this reverses the installation. Changes made since deployment are preserved.
Sign out and back in after recovery. Packages, services, groups and system rules are outside the
per-user backup.

If you have the old `.run` version, install once with `git clone` as above (your settings are backed up)
and from then on just use `labwsex update`.

## Single-file installer

Run `./make-bundle.sh` in the Git checkout to package the current commit. Local edits and
personal desktop files are excluded. Copy `dist/labwsex.run` and `dist/labwsex.run.sha256`
to the destination, then run these commands from the same directory.

```sh
sha256sum -c labwsex.run.sha256
sh labwsex.run
```

Minimal is the default. Use `sh labwsex.run --full` for optional applications.
The bundle contains the desktop sources. The package manager still needs network access
unless dependencies are installed and you use `--no-packages`. Use `sh labwsex.run --rollback`
to restore the previous desktop files. A bundle alone does not create a Git checkout for updates.

## Publishing changes (author only)

`./publish.sh "what changed"` copies the current desktop into this folder, commits and pushes it to GitHub.

**Distros:** Arch and derivatives (CachyOS, EndeavourOS, Manjaro) are fully supported. Fedora 41+ and
Debian 13 / Ubuntu 25.04+ should work; if a package is missing the installer says so and keeps going.
Older distros (Debian 12, Ubuntu 22.04/24.04) ship a labwc that is too old.

Run `./uninstall.sh` from the repository to restore or remove unchanged files listed in the
installation manifest. Without a manifest, removal stops before touching your desktop.

## What's included

| | |
|---|---|
| Taskbar | Start, windows (with text or icons only, grouped or not), pinned apps (drag to reorder), window previews with optional thumbnails and a close button on hover (minimized windows too), tray with the ^ overflow box, USB drives, Wi-Fi, Bluetooth, volume and battery icons (reorder by dragging, or drag them into the ^ box to hide them), right-click menus on every icon like Windows 10, keyboard layout picker, clock, notifications, show desktop |
| Panels | Wi-Fi, Bluetooth, sound (output/input), battery + brightness + power profile + night light, calendar, notifications: drawn by the taskbar itself in C, no extra programs |
| Settings | Windows 10 style app with search: Display (night light), Sound (devices and per-app volume), Notifications, Power, Clipboard, Bluetooth (pair and manage devices), Keyboard & mouse, Shortcuts, Network (Wi-Fi networks and passwords), Personalization, Taskbar, Start menu, Default apps, Date & time. Your settings file is backed up on every change |
| Start menu | Search as you type (most used apps first), smooth scrolling with touchpad momentum, right click with the app's own actions (e.g. Sober's settings), pin to Start/taskbar, uninstall for Flatpak apps |
| Desktop | Icons for your Desktop folder and the Recycle Bin: drag, rubber-band select, rename (F2), Delete to the Recycle Bin and Ctrl+Z to bring it back, copy/cut/paste, type a letter to jump to an icon, Properties (with Thunar) |
| Alt+Tab | Horizontal boxes with a preview of each window, its icon and name |
| Drives | Automatic mounting of eligible removable drives. Open internal volumes manually in Files |
| Clipboard | Win+V history like Windows 10: cards with text or images, "..." menu to pin or delete, Clear all, automatic paste |
| Screenshots | Win+Shift+S (area, window or full screen, like Windows 10) and Print Screen, to the clipboard and Pictures/Screenshots |
| Power | Screen off after 5 min on battery (10 plugged in), suspend after 15 (30), battery saver at 20 %, lock after 10 min, low/critical battery warnings |
| Look | Windows 10 dark style with your accent color; GTK and Qt apps get Windows-like title bar buttons and follow the accent color |
| Other | Volume/brightness OSD, Win+P for a projector or second screen, screen recording (OBS) |

## Everyday tasks

- **Startup apps** lets you add installed applications for the next labwc sign-in. Use Remove to stop launching them. Graphical authentication is off by default. Enable it only if you need an installed polkit agent and your session does not already run one.
- **Printers** opens the local CUPS web interface or system-config-printer when available. The installer does not start a print service.
- **Network** shows a browser button if NetworkManager reports captive or limited access. The button opens an HTTP page so the network can redirect you. No sign-in page is opened automatically.
- **Sound** lets you select a default device, change volume or mute a microphone. **Keyboard & mouse** manages up to four layouts and their variants. Use **Default apps** to choose file handlers.
- **Display** adjusts the desktop and Settings text independently. Reopen Settings after changing its text size. Try a resolution or scale and confirm before the countdown ends.

![Startup apps in the virtual test session](docs/startup.png)

## Desktop preferences

- **Settings → Taskbar → Window thumbnails** switches hover previews to compact icons and titles when disabled. Alt+Tab has a separate style setting.
- **Settings → Default apps → Files** selects the folder handler for Win+E. Thunar is a fallback.
- In Settings, press Ctrl+F to search and Escape to clear the search and return to navigation.
- Desktop Ctrl+Z restores the latest selection from the home Recycle Bin. It checks the original
  path and file identity and skips occupied destinations. Use the file manager for other volumes.
- The Wine focus workaround is opt-in. To enable it, create an empty file named
  `~/.config/labwc/enable-wine-foco`. On login it can edit the X11 settings of Wine prefixes.
  Removing the flag stops future runs. Existing Wine edits remain in place.

## Shortcuts

| Key | Action |
|---|---|
| Win | Start menu |
| Win+E | Files |
| Win+V | Clipboard history (Delete removes, Ctrl+P pins; kept across restarts) |
| Win+Shift+S | Snipping like Windows 10: area, window or full screen |
| Win+P | Project: PC only, duplicate, extend or second screen only |
| Win+I | Settings |
| Win+L | Lock |
| Win+D | Show desktop |
| Win+1…9 | Open or switch to the app at that taskbar position |
| Win+arrows | Snap windows (halves and corners) |
| Win+Ctrl+T | Always on top |
| Win+Space | Switch keyboard layout (if there is more than one) |
| Alt+Tab | Switch windows |
| Ctrl+Shift+Esc | Task manager |
| Ctrl+Alt+T | Terminal |
| Ctrl+Shift+↑/↓ | Volume |
| Ctrl+Shift+Space / ←/→ | Play/pause / previous or next track |

## Settings

Start menu > **Settings** (or Win+I, or right click on the desktop): accent color, wallpaper, icons, cursor,
resolution and scale of each display (with automatic revert after 15 s, like Windows), menu text size,
taskbar (top/bottom, height, clock, buttons, grouping), keyboard and touchpad, lock/suspend, notifications,
clipboard and default apps. Saved in `~/.config/labwc/settings.ini`; it uses nothing while closed.

## Files

- `~/.config/labwc/` shortcuts (`rc.xml`), desktop menu, scripts and the C parts (`src/`, rebuilt with `make -C ~/.config/labwc/src`)
- `~/.config/labwc/bin/labwc-shell` taskbar, windows, tray, notifications, desktop icons, wallpaper, automount, lock and clipboard history (a single program)
- `~/.config/labwc/wallpaper` image path or a `#rrggbb` color

## Troubleshooting

- **Black screen on login** (very old graphics): install with `--pixman` or add `WLR_RENDERER=pixman` to `~/.config/labwc/environment`.
- **The taskbar doesn't show up after a system update:** run `make -B -C ~/.config/labwc/src` and log in again.


## Development checks

Run from the repository root with the build dependencies installed. Use a temporary copy for
the build to keep generated protocol files out of the source tree.

```sh
work=$(mktemp -d)
cp -r src "$work/"
make -C "$work/src"
python3 tests/startup.py "$work/bin/labwc-settings"
python3 tests/files.py "$work/bin/labwc-settings"
dbus-run-session -- python3 tests/session.py "$work/bin"
python3 tests/packages.py
python3 tests/install.py
STRESS=15 IDLE=60 dbus-run-session -- sh src/bench.sh "$work/bin/labwc-shell"
```

The installation test deliberately breaks one build to verify recovery. The graphical tests
require labwc and wlr-randr. Headless rendering uses Pixman. Its memory figures describe the
test session only. The benchmark reports the compositor separately where permissions allow.
