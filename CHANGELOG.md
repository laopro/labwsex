# Changelog

## 0.1.0-dev · Unreleased

This is the first numbered development build. Existing installations may show a date and commit instead.

### Desktop
- The shell and Settings now prefer symbolic icons from your chosen theme and its parents, keeping the built-in Start, arrow and check icons.
- A new look, with the sizes of Windows 10 at 100% scale: 40-pixel taskbar, 30-pixel title bars, 12-pixel text, compact icons next to the clock and tighter menus.
- Colors, sizes and spacing of the taskbar, Start, search, right-click menus, calendar, clipboard history, Alt+Tab, tooltips, window previews, desktop icons, lock screen, shut down box, volume panel and indicator, screenshot bar and Settings now match a real Windows 10 (21H2, dark, without transparency), compared side by side.
- Settings opens on a home page with one tile per category, and the side list shows only the pages of the open category, like Windows 10. Typing searches all of them.
- Keyboard & mouse: choose the touchpad or a mouse from the list and only its settings show. Each mouse can have its own speed, acceleration, scrolling and buttons, for example the one of a remote session (Moonlight, Sunshine). All mice also get scrolling speed, reverse scrolling and left-handed buttons.
- Win+P has the compact look of Windows 10, with clearer line drawings of which screens are used.
- Search, the clock, the notification button and the muted volume pop-up have the sizes and positions of Windows 10.
- Search opens a little away from the left edge, like Windows 10, and stays open with your most used apps when the text is erased; Esc closes it.
- Start can shrink to just the app list, and Search is always as tall as Start.
- The notification panel looks like the Action Center of Windows 10: full height, grouped by app, with Night light, Project, Screen snip and All settings below. Night light left the battery panel. Hovering a notification or an app shows an X to remove it.
- Ctrl+A on the desktop no longer selects files that do not fit on the screen, so Delete cannot take them.
- Super+arrows do what Windows 10 does from every position, checked key by key against a real one: pressing the same side
  again moves the window to the other half, quarters go across, and Super+Shift+Up makes it as tall as the screen
- Super+Up brings back the window just minimized, also when another one is open
- Super+M only minimizes, Super+Shift+M brings the windows back, and Super+Home minimizes the others
- Hidden icons work as in Windows 10, looked at in a real one: icons fall where they are dropped, on the bar and in the ^ box,
  and keep that order; dragging one out of the bar opens the box, which sits centered over its arrow, shows names, and stays
  open after a drag and under the menu of an icon
- Less work while moving the pointer: sliders, the hidden icons box and the screenshot bar only redraw the part that changes.
- Fixed: the arrow keys on a volume or brightness slider could move it 6% instead of 5%, tray icon click areas drifted into the next item, and two notifications could end up with the same number.
- Win+V: choosing a picture while in a terminal now pastes it (Ctrl+V) instead of doing nothing.
- Text uses Selawik, Microsoft's open font with the shape of the Windows 10 one, with real semibold titles instead of smeared ones. It comes with labwsex.
- New thin-line icons for the network, volume, battery, Bluetooth, Start and Settings, all in the same style. App icons still follow your icon theme.
- Start shows the Windows-like logo unless you choose a text or picture. New installs show taskbar icons without labels and combined, like Windows.
- Settings is laid out like Windows 10: each control under its name. The options for the size of the taskbar, title bars, text, Start and the clipboard are gone; "Use small taskbar buttons" makes the taskbar 30 pixels high. A taskbar that was shorter than 36 pixels becomes a small one.
- Desktops with many files use less CPU: when a file changes, only its icon is read and drawn again.
- Copying hundreds of files and pasting them pastes all of them.
- Notifications with big pictures no longer fill the memory while they wait on the screen, and changing the volume doesn't redraw them.
- Win+V releases the pictures you already scrolled past. The lock screen with a plain color no longer keeps a full picture in memory.
- "Extract" and "Compress" say so if the result can't be saved.
- Settings > Power is in order: screen, sleep, power button and lid, power mode and battery.
- Power mode: one for battery and another for plugged in. Each is remembered and comes back by itself when you plug in or unplug.
- Battery saver can be always on while on battery, or turned on and off in the battery panel. The battery icon shows it.
- Choose what closing the lid does, on battery and plugged in, without a password.
- Limit battery charging, on laptops that can do it, so the battery lasts more years.
- The screen turns off one minute after you stop using it while locked (it can be turned off), and never while an app is playing a video.
- Before turning off, the screen dims softly to half, 15 seconds before. If the taskbar restarts while it is dimmed, the brightness comes back.
- The right-click menu of a desktop icon now depends on the file: Extract here and Extract to a folder for archives, Set as desktop background for pictures, Open in terminal for folders, Run and Run in terminal for programs and scripts, and the app's own actions (such as New window) and Pin to taskbar for app shortcuts. Any file can also be compressed to ZIP or have its path copied, and your own custom actions from Thunar are there too.
- Open with is always there: your default app goes first, it opens all the selected files, and "Choose another app…" lists every app and can remember your choice.
- The icon in the title bar of a window is at the left edge, as in Windows 10, instead of in the middle of its button.
- KDE apps such as KolourPaint no longer show black icons on a dark background, if KDE's Qt plugin (plasma-integration) is installed. It applies the next time you sign in.
- Win+1 to 9 count the buttons you see when windows of the same app are combined.
- The desktop no longer freezes with a pipe named like an app, nor when a file is deleted while you rename it. Undo never sends a file that was not yours to undo to the Recycle Bin.
- Clipboard: after copying a password, the text copied just before it is never offered again; and what you copied stays even if the app closes at once.
- Less work: notifications that never expire are limited, icon theme data is freed after closing Start, and fewer programs are run when copying or changing the volume.
- Settings > Shortcuts is easier: click a shortcut and press the new keys, even if they are already in use (it says by what, and offers to replace it). Shortcuts are in groups, and a new one only asks for the keys and the command to run.
- Window screenshots (Win+Shift+S) also find dialogs and small windows that open from another one, instead of taking the whole screen.
- New touchpad option, off by default: Mac-style clicks. Press to click and press with two fingers to right click; taps and the right corner are off (Settings > Keyboard & mouse).
- Screenshots of an area (Win+Shift+S) also work with two clicks, one for each corner, without holding the button.
- The terminal and web browser chosen in Settings > Default apps are also the ones that Thunar and other apps open, even with XFCE or KDE installed.
- Window screenshots (Win+Shift+S) find every window, also behind others or while their content changes: they are looked for before the tool shows up.
- Taskbar thumbnails of GTK apps no longer show a black border.
- Window screenshots (Win+Shift+S) of GTK apps end at the edge of the window, without the space around it.
- Bluetooth stays as you left it after restarting or hibernating. It is remembered by the system, the same way GNOME and KDE do it.
- Bluetooth was rewritten. Several devices can connect at once, a device you disconnect stays disconnected, the list updates by itself, and each device shows what it is doing. A failed connection no longer removes the pairing. Keyboards show the code to type. Opening the panel no longer moves the sound to the headphones. The panel works like the Wi-Fi one: click a device to see its buttons, and rows no longer move while you are about to click.
- The settings link of each taskbar panel (Wi-Fi, Bluetooth, battery…) stays at the bottom and is always visible, even with a long list.
- One click of the wheel is one step again on the sliders and the calendar of the panels (it was six), and on the volume, battery and tray icons of the taskbar. Slow two-finger movements count there too.
- Moving and resizing windows by dragging (Settings > Personalization) is now done with Super instead of Alt, so Alt + click always reaches games and programs.
- Super + Shift + Tab goes backwards, like Alt + Shift + Tab.
- Start, the panels and the right click menus only work on the rows that change, and long texts are no longer measured whole.
- Scrolling the clipboard history (Win+V) no longer stutters: each frame is drawn about 100 times faster.
- Two-finger scrolling in Start, the clipboard and the panels follows slow movements, stops where your fingers stop, and glides in step with the screen.
- Start, the taskbar menus and panels use less than half the processor while you move the mouse or scroll: only the row or list that changed is drawn.
- One set of colors for everything: the menus, panels, notifications, lock screen, Alt+Tab and Settings now share the same greys. Menus follow the layout of Windows 10 more closely: tighter rows, and separators from side to side.
- Devices that got stuck at "Pairing…" finish connecting by themselves, and headphones no longer ask you to accept a code they cannot show.
- Pairing requests that you did not start are rejected.
- Hibernate after sleeping for (Settings > Power) always shows what the system will really do, even if the password was wrong.
- Joining a Wi-Fi network says when it failed, and other programs can no longer see the password while it connects.
- The mouse wheel and two-finger scrolling no longer change menus, sliders and numbers in Settings while you move down a page.
- If the computer is turned off while battery saver is on, the power mode and brightness you had come back when you plug it in.
- Settings no longer brings back old values: it saves only what you changed, so changes made from the taskbar while it is open are kept. Several quick changes in a row are applied in order.
- Menus open their submenus to the side, like Windows, also in the menus of tray apps. The mouse can cross to them diagonally, and the arrow keys go in and out.
- Every taskbar button has a tooltip: the network name, the volume, how many notifications are new, the full date, the keyboard language, and what each tray app says about itself.
- New Windows shortcuts: Win+X (Start button menu), Win+A (notifications), Win+K (Bluetooth), Win+S (search) and Win+M (minimize everything). Existing installations get them unless the key is already in use.
- Settings is a single window: opening another page from a menu, Start or a shortcut changes the page of the one already open.
- A laptop that is plugged in but not charging, for example with a charge limit, counts as plugged in: it no longer sleeps early or turns on battery saver.
- The mouse wheel over the Start tiles moves one row at a time, and the clipboard panel no longer flashes "Nothing here" while it loads.
- GTK apps look the way you or your other desktop set them: labwsex no longer has a GTK theme of its own, and updating removes the one it had. The accent color is for the desktop and Settings.
- Screen readers and receiving files by Bluetooth work: labwsex no longer turns off those services.
- After sleep the screen comes back with the right time already on the lock screen, not the time it went to sleep, and typing works at once. The computer also waits to be locked before every sleep.
- Settings rows line up with their controls. Alt+Tab options moved to Personalization, and compact icons to Taskbar. Win+P is listed as "Project to another screen".
- App names, and the actions in their right-click menu, follow the system language in the standard order (`LC_ALL`, `LC_MESSAGES`, `LANG`).
- Icon themes are read in a single pass, so Start opens with much less CPU the first time it meets a new icon.
- Choose the default terminal in Settings > Default apps. Every "open a terminal" action uses it.
- Ctrl+Z and Ctrl+Y share one history between the desktop and Thunar: moves, copies, renames and deletions are undone in order from either one. Thunar needs a small extension that the installer adds.
- Maximized windows no longer end up behind the taskbar when it restarts.
- Window screenshots also work when the pointer has not moved since the screen froze. They include the title bar again. Title bar icons are smaller.
- Panels no longer block the other windows: the wheel works behind them, and changing window closes them and moves the keyboard to the window you see. Menus close too. Alt+F4 closes an open panel, menu or Start before any window.
- Files dragged from Thunar and other apps land on the desktop cell where they were dropped. They are moved within a disk and copied from another one, like in Windows. "Open Terminal Here" in Thunar works without the rest of XFCE.
- Every menu, panel, tooltip and notification shares one set of colors, taken from the Windows 10 dark context menu. Links are easier to read.
- The battery panel shows a large percentage, the clipboard opens next to the tray, and the taskbar menu has "Show the desktop".
- Settings draws its own icons, which makes it start with less CPU.
- Choose applications to launch when signing in to labwc. Graphical polkit prompts are optional.
- Open printer management and local CUPS from Settings. Open a sign-in page on networks that NetworkManager identifies as captive or limited.
- Mute the default microphone or speakers. Change desktop and Settings text sizes independently. Display scales include 250% and 300%.
- Keep internal filesystems manual. Only eligible removable volumes are automatically mounted.
- Reuse search scores, index cached icons and read small previews of pinned clipboard text.

### Maintenance
- Title bar icons are smaller, close to the size Windows uses.
- The author-only publishing scripts are gone.
- swaylock, slurp and brightnessctl are no longer needed: the shell does all of it. They stay installed if you had them.
- The first GTK app of a session, such as Thunar, opens about 0.2 s sooner: the desktop portal no longer tries to start the KDE one.
- Window titles with emoji or letters of other alphabets no longer keep the system font cache loaded (1 to 2 MB).
- The emoji panel is gone, with its Win+. and Win+; shortcuts: a third of the program was its table. Updates remove those shortcuts from an existing `rc.xml`, unless you gave them another use. Emojis still show in titles and notifications.
- Reading and saving files, D-Bus values, screen brightness, `.desktop` commands and Settings dialogs each have one shared function instead of repeated copies.
- Reject malformed tray images and oversized notifications. Handle PAM prompts according to their type and clear discarded password bytes.
- Keep the installer out of the system's disk authorization policy. Previously installed policies are unchanged.
- About 12,000 fewer lines of copied code: PNG pictures are read with the system libpng and the standard Wayland protocols come from `wayland-protocols` (a new build dependency). Large PNG wallpapers need less memory while loading.
- The wallpaper chooser accepts every format GTK can read, WebP included; it keeps a JPEG copy of the ones the shell cannot read. A GIF or BMP wallpaper chosen before must be chosen again.
- The source is split into one file per topic, with a map and recipes in `AGENTS.md`. Settings, commands and panels are tables. `./dev.sh` builds, tests and installs.
- Updating now also applies the small window icons and the Alt+Tab look, and removes scripts that are no longer used.
- A program that hangs no longer freezes the taskbar: clipboard edits, Bluetooth and power mode changes run in the background.
- Start opens as tall as search (14 rows by default) and always fits the screen.
- With several monitors, panels opened from the keyboard appear where the active window is.
- Win+Up and "Always on top" are handled by the bar itself. The `panel` and `osd` scripts are gone; updates convert an existing `rc.xml`.
- Run `labwsex diagnose` for a local text report. No background collector or automatic upload.
- Add an Arch Linux CI job and a startup selection test.

### Migration
If you edited `~/.config/labwc/autostart`, review `autostart.labwc-new` after updating.
The optional startup list needs the new launch hook at the next sign-in. Any previous system rule
at `/etc/polkit-1/rules.d/50-udisks-mount.rules` remains under administrator control.
