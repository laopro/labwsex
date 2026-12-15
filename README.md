# labwsex

A Windows 10-style desktop on top of **labwc** (Wayland), made for low-end computers.
At idle the whole desktop (compositor + taskbar + notifications) uses about **120 MB** of RAM and
the taskbar barely touches the CPU (about 0.07 % on average). Everything else (menus, panels, previews,
screenshots) only exists while it is open.

![Settings](docs/settings.png)

| Start menu | Clipboard (Win+V) |
|---|---|
| ![Start menu](docs/start.png) | ![Clipboard](docs/clipboard.png) |

## Install

```sh
git clone https://github.com/laopro/labwsex
sh labwsex/install.sh          # asks before touching the system
```

Then log out and pick **labwc**. If there is no login screen, the installer offers to start it when you
log in on tty1. You can delete the cloned folder afterwards.

## Update

```sh
labwsex update     # downloads what's new and applies it right away; your settings, wallpaper and keyboard stay
labwsex check      # only tells you if there is something new
labwsex version
```

Also in **Settings > About > Check for updates**.

**What is kept when updating:** your Settings (`settings.ini`, not part of the package), keyboard and
`environment` variables, wallpaper, default apps, GTK settings, displays (`monitors`) and any file you edited
by hand. A file is only replaced if it changed in the package and you didn't edit it; if you did, the new
version is placed next to it as `NAME.labwc-new` so you can compare. Only missing packages are installed (the
rest of the system is not upgraded), the C code is only rebuilt if it changed, and the taskbar only restarts
if needed. A backup is saved before every update in `~/.config/labwc-ligero-respaldo-DATE` (the last 3 are kept).

If you have the old `.run` version, install once with `git clone` as above (your settings are backed up)
and from then on just use `labwsex update`.

## Offline / single file

`./make-bundle.sh` creates `dist/labwsex.run`; on the other computer: `sh labwsex.run` (`--yes` for no questions).

## Publishing changes (author only)

`./publish.sh "what changed"` copies the current desktop into this folder, commits and pushes it to GitHub.

**Distros:** Arch and derivatives (CachyOS, EndeavourOS, Manjaro) are fully supported. Fedora 41+ and
Debian 13 / Ubuntu 25.04+ should work; if a package is missing the installer says so and keeps going.
Older distros (Debian 12, Ubuntu 22.04/24.04) ship a labwc that is too old.

Your previous config is copied to `~/.config/labwc-ligero-respaldo-DATE`. To remove it: `./uninstall.sh`.

## What's included

| | |
|---|---|
| Taskbar | Start, windows (with text or icons only, grouped or not), pinned apps (drag to reorder), window previews with live thumbnails and a close button on hover (minimized windows too), tray with the ^ overflow box, USB drives, Wi-Fi, Bluetooth, volume and battery icons (reorder by dragging, or drag them into the ^ box to hide them), right-click menus on every icon like Windows 10, keyboard layout picker, clock, notifications, show desktop |
| Panels | Wi-Fi, Bluetooth, sound (output/input), battery + brightness + power profile + night light, calendar, notifications: drawn by the taskbar itself in C, no extra programs |
| Settings | Windows 10 style app with search: Display (night light), Sound (devices and per-app volume), Notifications, Power, Clipboard, Bluetooth (pair and manage devices), Keyboard & mouse, Shortcuts, Network (Wi-Fi networks and passwords), Personalization, Taskbar, Start menu, Default apps, Date & time. Your settings file is backed up on every change |
| Start menu | Search as you type (most used apps first), smooth scrolling with touchpad momentum, right click with the app's own actions (e.g. Sober's settings), pin to Start/taskbar, uninstall for Flatpak apps |
| Desktop | Icons for your Desktop folder and the Recycle Bin: drag, rubber-band select, rename (F2), Delete to the Recycle Bin and Ctrl+Z to bring it back, copy/cut/paste, type a letter to jump to an icon, Properties (with Thunar) |
| Alt+Tab | Horizontal boxes with a preview of each window, its icon and name |
| Drives | Automatic mounting of USB drives and partitions; Windows partitions with fast startup open read-only |
| Clipboard | Win+V history like Windows 10: cards with text or images, "..." menu to pin or delete, Clear all, automatic paste |
| Screenshots | Win+Shift+S (area, window or full screen, like Windows 10) and Print Screen, to the clipboard and Pictures/Screenshots |
| Power | Screen off after 5 min on battery (10 plugged in), suspend after 15 (30), battery saver at 20 %, lock after 10 min, low/critical battery warnings |
| Look | Windows 10 dark style with your accent color; GTK and Qt apps get Windows-like title bar buttons and follow the accent color |
| Other | Volume/brightness OSD, Win+P for a projector or second screen, screen recording (OBS) |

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
