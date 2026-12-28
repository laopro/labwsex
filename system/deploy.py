"""Build in isolation and manage only the per-user files installed by labwsex."""
import fcntl
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HOME = Path.home()
CFG = Path(os.getenv("XDG_CONFIG_HOME") or HOME / ".config")
DATA = Path(os.getenv("XDG_DATA_HOME") or HOME / ".local/share")
STATE = DATA / "labwc-ligero"
ROOT = CFG / "labwc"
MANIFEST = STATE / "managed.json"
# No longer shipped, with the digest of the last version: old installs may not have them in the manifest
OBSOLETE = {ROOT / "panel": "e715ea4e0103ca4e948100091e3686e6590425e2b0b98f092b1866e975b4d535",
            ROOT / "osd": "b0019428f62d915a085e9a8f08588d4ec3bf0718c25f42549886e39404e421d4",
            HOME / ".local/bin/xfce4-mime-helper": "be1e9f6afa6bc31df512ec13a17622ea2134a318db6b7a6dc0fa84c5b8464f83",
            **{CFG / f"systemd/user/{service}.service.d/no-labwc.conf": "57f6130c56af132045cbf2468ccc3721af24a91d80d0cf90ff3591a743ac788c"
               for service in ("obex", "at-spi-dbus-bus")}}
# apply updates its own lines in these, so the user's copy goes through it instead of being replaced
MERGED = (ROOT / "rc.xml", ROOT / "themerc-override")
JOURNAL = STATE / "previous.json"
OBJECTS = STATE / "backups"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def atomic(path, data, mode=0o600):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        try:
            tmp.write(data)
            tmp.flush()
            os.fchmod(tmp.fileno(), mode)
            os.replace(tmp.name, path)
        finally:
            Path(tmp.name).unlink(missing_ok=True)


def snapshot(path):
    if path.is_symlink():
        raise ValueError(f"Refusing to replace symbolic link {path}")
    if not path.exists():
        return None
    if not path.is_file():
        raise ValueError(f"Expected a regular file at {path}")
    data = path.read_bytes()
    key = digest(data)
    if not (OBJECTS / key).exists():
        atomic(OBJECTS / key, data)
    return [key, path.stat().st_mode & 0o777]


def restore(path, item):
    if item is None:
        path.unlink(missing_ok=True)
    else:
        data = (OBJECTS / item[0]).read_bytes()
        if digest(data) != item[0]:
            raise ValueError(f"Backup damaged for {path}")
        atomic(path, data, item[1])


def load(path):
    return json.loads(path.read_text()) if path.exists() else {}


def rollback():
    changes = load(JOURNAL)
    if not changes:
        raise ValueError("No previous installation to restore.")
    for name, (before, after) in reversed(list(changes.items())):
        path = Path(name)
        if path.is_symlink() or snapshot(path) not in (before, after):
            print(f"Keeping newer local edits in {path}")
            continue
        restore(path, before)
    JOURNAL.unlink()
    print("Previous desktop files restored. Sign out and back in.")


def transaction(changes):
    if not changes:
        return
    atomic(JOURNAL, json.dumps(changes).encode())
    try:
        for name, (before, after) in changes.items():
            path = Path(name)
            if snapshot(path) != before:
                raise ValueError(f"{path} changed during installation")
            restore(path, after)
    except BaseException:
        rollback()
        raise


def uninstall():
    managed = load(MANIFEST)
    if not managed:
        raise ValueError("No installation manifest. Nothing was removed.")
    changes = {}
    for name, (original, installed) in managed.items():
        path = Path(name)
        if path.is_symlink() or not path.is_file() or snapshot(path) != installed:
            print(f"Keeping local change: {path}")
        else:
            changes[name] = [installed, original]
    changes[str(MANIFEST)] = [snapshot(MANIFEST), None]
    transaction(changes)
    remove_window_icons()
    remove_app_changes()
    print("Desktop files removed. Kept personal files, recovery data, packages and system settings.")


def prepare(stage, updating, pixman, tty):
    """Stage binaries, templates and generated settings away from the running desktop."""
    desktop = stage / ".config/labwc"
    shutil.copytree("src", desktop / "src")
    sources = [p for p in (desktop / "src").rglob("*") if p.is_file()]
    # Check for source edits before building or reusing existing binaries.
    previous = load(MANIFEST)
    rebuild = False
    for src in sources:
        dest = ROOT / src.relative_to(desktop)
        template = Path('src') / src.relative_to(desktop / 'src')
        expected = template.read_bytes()
        if not dest.is_file() or dest.is_symlink() or dest.read_bytes() != expected:
            rebuild = True
        if str(dest) in previous and dest.is_file() and not dest.is_symlink():
            if snapshot(dest) != previous[str(dest)][1]:
                print(f"Replacing local source edit: {dest} (previous copy kept in recovery data)")
    names = ("labwc-shell", "labwc-settings", "labwc-msg", "labwsex-thunar.so")
    for name in names:
        path = ROOT / "bin" / name
        if not os.access(path, os.X_OK) or str(path) not in previous:
            rebuild = True
        elif snapshot(path) != previous[str(path)][1]:
            rebuild = True  # rebuilt by hand or by an older update: build again from this version
    # the binaries must always come from these sources: rebuild whenever the sources changed
    built = digest(b"".join(p.relative_to(desktop).as_posix().encode() + b"\0" + p.read_bytes() for p in sorted(sources)))
    stamp = STATE / "built-from"
    if not stamp.is_file() or stamp.read_text().strip() != built:
        rebuild = True
    if rebuild:
        subprocess.run(["make", "-s", f"-j{os.cpu_count() or 1}", "-C", desktop / "src"], check=True)
    else:
        (desktop / "bin").mkdir()
        for name in names:
            shutil.copy2(ROOT / "bin" / name, desktop / "bin" / name)
    files = {ROOT / p.relative_to(desktop): p for p in sources}
    (stage / "built-from").write_text(built + "\n")
    files[stamp] = stage / "built-from"
    for name in names:
        binary = desktop / "bin" / name
        if not os.access(binary, os.X_OK):
            raise ValueError(f"Build did not produce {name}")
        files[ROOT / "bin" / name] = binary
    for base, dest, tmp in (("config", CFG, stage / ".config"),
                             ("themes", HOME / ".themes", stage / ".themes"),
                             ("applications", DATA / "applications", stage / "apps"),
                             ("fonts", DATA / "fonts/labwsex", None),
                             ("extras/icons", HOME / ".icons", None)):
        for src in Path(base).rglob("*"):
            if not src.is_file():
                continue
            rel = src.relative_to(base)
            target = dest / rel
            if not tmp:
                files[target] = src
                continue
            out = tmp / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            content = src.read_bytes().replace(b"@CFG@", os.fsencode(ROOT)).replace(b"@HOME@", os.fsencode(HOME))
            out.write_bytes(content)
            shutil.copymode(src, out)
            files[target] = out
    for name in ("settings.ini", "environment", *(["themerc-override"] if updating else [])):
        if (ROOT / name).is_file():
            shutil.copyfile(ROOT / name, desktop / name)
    rc = ROOT / "rc.xml"
    if updating and rc.is_file():  # the user's own rc.xml goes on, with labwsex's new pieces; apply below brings the rest up to date
        staged = desktop / "rc.xml"
        staged.write_text(merge_rc(rc.read_text(), staged.read_text()))
    # apply uses session services when run interactively. Never contact those in staging.
    env = dict(HOME=str(stage), PATH=os.environ["PATH"], GSETTINGS_BACKEND="memory",
               XDG_CONFIG_HOME=str(stage / ".config"), XDG_DATA_HOME=str(stage / "data"))
    subprocess.run(["sh", desktop / "apply", "--stage"], env=env, check=True)
    for name in ("rc.xml", "menu.xml"):
        p = desktop / name
        p.write_bytes(p.read_bytes().replace(os.fsencode(desktop), os.fsencode(ROOT)))
    if not (CFG / "labwc-mimeapps.list").exists():
        # Leave existing desktop associations in control, especially in minimal mode.
        mime = stage / ".config/labwc-mimeapps.list"
        mime.write_text("[Default Applications]\n")
    if pixman:
        p = desktop / "environment"
        lines = [line for line in p.read_text().splitlines() if not line.startswith("WLR_RENDERER=")]
        p.write_text("\n".join(lines + ["WLR_RENDERER=pixman", ""]))
    if tty:
        line = '[ "$(tty)" = /dev/tty1 ] && [ -z "${WAYLAND_DISPLAY:-}" ] && exec labwc # labwc-ligero\n'
        for name in (".profile", ".bash_profile", ".zprofile"):
            p = HOME / name
            if name == ".bash_profile" and not p.exists():
                continue
            if name == ".zprofile" and not shutil.which("zsh"):
                continue
            old = p.read_text() if p.exists() else ""
            if "labwc-ligero" not in old:
                out = stage / name
                out.write_text(old + "\n" + line)
                out.chmod(p.stat().st_mode & 0o777 if p.exists() else 0o600)
                files[p] = out
        if shutil.which("fish"):
            out = stage / "tty.fish"
            out.write_text("if status is-login; and test (tty) = /dev/tty1; and not set -q WAYLAND_DISPLAY\n    exec labwc\nend\n")
            files[CFG / "fish/conf.d/labwc-ligero.fish"] = out
    files[HOME / ".local/bin/labwsex"] = Path("bin/labwsex")
    files[STATE / "deploy.py"] = Path("system/deploy.py")
    if Path(".git").exists():
        repo = STATE / "repo"
        if not repo.exists():
            subprocess.run(["git", "clone", "--quiet", "--no-hardlinks", ".", repo], check=True)
            subprocess.run(["git", "-C", repo, "remote", "set-url", "origin",
                            "https://github.com/laopro/labwsex"], check=True)
        head = subprocess.check_output(["git", "rev-parse", "HEAD"])
        (stage / "installed").write_bytes(head)
        files[STATE / "installed"] = stage / "installed"
        release = Path("RELEASE").read_text().strip()
        (stage / "VERSION").write_text(f"{release} ({head.decode().strip()[:7]})\n")
        files[ROOT / "VERSION"] = stage / "VERSION"
    elif Path("RELEASE").is_file():
        files[ROOT / "VERSION"] = Path("RELEASE")
    elif Path("VERSION").is_file():
        files[ROOT / "VERSION"] = Path("VERSION")
    return files


def outdated_shells():
    """Pids of this user's running labwc-shell that are not the installed binary (e.g. an earlier update did not reload it)."""
    installed = ROOT / "bin/labwc-shell"
    for pid in Path("/proc").glob("[0-9]*"):
        try:
            if pid.stat().st_uid != os.getuid() or (pid / "comm").read_text().strip() != "labwc-shell":
                continue
            exe = os.readlink(pid / "exe")
            if Path(exe.removesuffix(" (deleted)")) != installed:
                continue  # another session or a test copy: not ours
            if exe.endswith(" (deleted)") or (pid / "exe").read_bytes() != installed.read_bytes():
                yield int(pid.name)
        except OSError:
            continue


def restart_old_shell():
    """Shells from before "reload-shell" existed ignore it: stop them and start the installed one."""
    for _ in range(20):
        time.sleep(0.2)
        old = list(outdated_shells())
        if not old:
            return
    for pid in old:
        os.kill(pid, signal.SIGTERM)
    time.sleep(0.5)
    subprocess.Popen([ROOT / "bin/labwc-shell"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL, start_new_session=True)
    print("Restarted the taskbar with the new version.")


def merge_rc(current, template):
    """Update labwsex's Alt+Tab pieces and drop retired shortcuts, keeping the rest of a user's rc.xml."""
    current = re.sub(r'[ \t]*<keybind\b[^>]*>\s*<action name="Execute" command="[^"]*labwc-msg emoji"\s*/>\s*</keybind>\n?', "", current)  # the emoji panel is gone
    # the user's own shortcuts: apply writes them again from their file. For some hours it also held copies of Alt+Tab
    current = re.sub(r' *<!-- mis-atajos: inicio \(Settings > Shortcuts\) -->.*?<!-- mis-atajos: fin -->\n?', "", current, flags=re.S)
    keybind = re.search(r'<keybind\b(?=[^>]*\bkey="A-Tab")[^>]*>.*?</keybind>', template, re.S)
    if not keybind:
        return current
    pattern = r'<keybind\b(?=[^>]*\bkey="A-Tab")[^>]*>.*?</keybind>'
    if re.search(pattern, current, re.S):
        current = re.sub(pattern, lambda _: keybind.group(0), current, count=1, flags=re.S)
    else:
        current = re.sub(r'(?=<keybind\b(?=[^>]*\bkey="A-S-Tab"))', lambda _: keybind.group(0) + "\n    ", current, count=1)
    if not re.search(r'<windowSwitcher\b', current):  # old rc.xml without it: add labwsex's (thumbnails only)
        block = re.search(r'[ \t]*<windowSwitcher\b.*?</windowSwitcher>\n?', template, re.S)
        if block and "</labwc_config>" in current:
            i = current.rindex("</labwc_config>")
            current = current[:i] + block.group(0) + current[i:]
    for key in ("W-i", "W-Pause", "W-x", "W-a", "W-k", "W-s", "W-m", "W-S-Tab"):
        new = re.search(rf'[ \t]*<keybind key="{key}">.*</keybind>\n', template)
        old = re.search(rf'[ \t]*<keybind\b[^>]*\bkey="{key}".*?</keybind>\n?', current, re.S)
        if new and old and 'identifier="labwc-settings"' in old.group(0):  # Win+I before "labwc-msg settings"
            current = current.replace(old.group(0), new.group(0), 1)
        elif new and not old and "</keyboard>" in current:
            i = current.rindex("\n", 0, current.index("</keyboard>")) + 1
            current = current[:i] + new.group(0) + current[i:]
    osd_new = re.search(r'<osd\b[^>]*/>', template)  # the thumbnails and their label, as labwsex ships them
    sw = re.search(r'<windowSwitcher\b[^>]*>.*?</windowSwitcher>', current, re.S)
    if osd_new and sw and re.search(r'<osd\b[^>]*/>', sw.group(0)):
        block = re.sub(r'<osd\b[^>]*/>', lambda _: osd_new.group(0), sw.group(0), count=1)
        current = current[:sw.start()] + block + current[sw.end():]
    root = re.search(r'<windowSwitcher\b([^>]*?)(/?)>', current)
    if root:
        attrs = root.group(1)
        for key in ("preview", "outlines"):
            attr = f'{key}="no"'
            if re.search(rf'\b{key}="[^"]*"', attrs):
                attrs = re.sub(rf'\b{key}="[^"]*"', attr, attrs, count=1)
            else:
                attrs += " " + attr
        current = current[:root.start()] + "<windowSwitcher" + attrs + root.group(2) + ">" + current[root.end():]
    return current


def window_icons():
    """The small title bar icons, written by apply outside the labwc folder. Without them labwc uses the normal ones."""
    try:
        subprocess.run(["sh", ROOT / "apply", "--title-icons"], check=False, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        print("Could not make the title bar icons. They are made at the next login.")


def remove_window_icons():
    icons = DATA / "icons/Win"  # only if labwsex made them
    if (icons / "index.theme").is_file() and "\nName=labwsex title bar" in (icons / "index.theme").read_text():
        shutil.rmtree(icons)


def remove_app_changes():
    """Until December 2026 labwsex gave GTK apps its own theme and turned off accessibility. Take out only that,
    and go back to the user's theme."""
    def drop(path, ours):
        if path.is_file() and not path.is_symlink():
            text = path.read_text()
            kept = "".join(line for line in text.splitlines(True) if not ours(line))
            if not kept.strip():
                path.unlink()
            elif kept != text:
                path.write_text(kept.rstrip("\n") + "\n")
    drop(CFG / "gtk-4.0/gtk.css", lambda line: "/themes/labwsex/accent.css" in line)
    drop(ROOT / "environment", lambda line: line.strip() in
         ("GTK_THEME=labwsex", "GTK_THEME=Adwaita:dark", "NO_AT_BRIDGE=1", "GTK_A11Y=none"))
    theme = DATA / "themes/labwsex"
    for name in ("accent.css", "gtk-3.0/gtk.css", "gtk-4.0/gtk.css", "index.theme"):
        (theme / name).unlink(missing_ok=True)
    for folder in (theme / "gtk-3.0", theme / "gtk-4.0", theme):
        if folder.is_dir() and not any(folder.iterdir()):
            folder.rmdir()
    (STATE / "session-pending").unlink(missing_ok=True)
    if os.getenv("DBUS_SESSION_BUS_ADDRESS") and shutil.which("gsettings"):
        key = ["org.gnome.desktop.interface", "gtk-theme"]
        if "'labwsex'" in subprocess.run(["gsettings", "get", *key], capture_output=True, text=True, check=False).stdout:
            own = CFG / "gtk-3.0/settings.ini"  # what KDE or another desktop has there
            name = re.search(r"^gtk-theme-name *= *(\S.*)$", own.read_text() if own.is_file() else "", re.M)
            subprocess.run(["gsettings", "set", *key, name[1].strip()] if name else ["gsettings", "reset", *key], check=False)


def install(stage, updating, pixman, tty):
    managed = load(MANIFEST)
    changes = {}
    legacy = STATE / "installed.sha"
    hashes = {}
    if legacy.exists():
        for line in legacy.read_text().splitlines():
            if "  " in line:
                key, name = line.split("  ", 1)
                hashes[name] = key
    generated = {str(ROOT / "rc.xml"), str(ROOT / "menu.xml")}  # apply rewrites these from settings.ini
    for name, entry in list(managed.items()):  # 0325346 saved bare legacy hashes: repair them
        if any(isinstance(v, str) for v in entry):
            path = Path(name)
            snap = snapshot(path) if path.is_file() and not path.is_symlink() else None
            if snap and (snap[0] in entry or name in generated):
                managed[name] = [snap, snap]
            else:
                del managed[name]
    fresh = not updating and not managed and not legacy.exists() and not (ROOT / "settings.ini").exists()
    files = prepare(stage, updating, pixman, tty)
    if updating and not managed:
        # Installed by an older labwsex (no manifest): adopt its files as ours, so they update normally.
        # prepare() already rebuilt the binaries, since none of them is in a manifest yet.
        current = {}
        for source in Path("config").rglob("*"):
            if source.is_file():
                target = CFG / source.relative_to("config")
                current[str(target)] = snapshot(target)
        for source in Path("src").rglob("*"):
            if source.is_file():
                current[str(ROOT / source)] = snapshot(ROOT / source)
        for name, key in hashes.items():
            if name.startswith("pkg:"):
                continue
            path = Path(name)
            snap = snapshot(path) if path.is_file() and not path.is_symlink() else None
            if snap and (snap[0] == key or name in generated):
                current[name] = snap      # what the old installer wrote, untouched
            else:
                current.pop(name, None)   # edited by the user: the new version goes to .labwc-new
        for path, value in current.items():
            if value is not None and path not in managed:
                managed[path] = [value, value]
    if fresh:
        (stage / "welcome-pending").touch()
        files[STATE / "welcome-pending"] = stage / "welcome-pending"
    for path, src in files.items():
        name = str(path)
        if path.is_symlink():
            print(f"Keeping symbolic link: {path}")
            continue
        if path.exists() and (path in (CFG / "labwc-mimeapps.list", ROOT / "wallpaper") or
                              (path == ROOT / "environment" and not pixman)):
            continue
        before = snapshot(path)
        merging = updating and path in MERGED and before is not None
        after = snapshot(src)
        original, installed = managed.get(name, (before, None))
        if before == after:
            if name in managed or ROOT in path.parents:
                managed[name] = [original, after]  # already identical: ours from now on
            continue
        local = before and installed and before != installed and not merging
        legacy_owned = before and hashes.get(name) == before[0]
        foreign = before and not installed and not legacy_owned and ROOT not in path.parents and STATE not in path.parents
        legacy_edit = updating and before and not installed and ROOT in path.parents and not legacy_owned
        if path.parent == ROOT / "bin" or path == ROOT / "VERSION" or ROOT / "src" in path.parents:
            legacy_edit = False
        if merging:  # only labwsex's own pieces changed: the user's own lines stay, so it is safe to write
            foreign = legacy_edit = False
        if path == HOME / ".local/bin/labwsex" and updating and path.is_file() and b"github.com/laopro/labwsex" in path.read_bytes():
            foreign = False
        if path == ROOT / "environment" and pixman:
            local = False
        if updating and path.parent == DATA / "applications" and path.is_file() and f"Exec={ROOT}/bin/".encode() in path.read_bytes():
            local = foreign = False  # labwsex's own entries: an old one could call a command that no longer exists
        if updating and path.parent == HOME / ".themes/Win/openbox-3" and path.name != "themerc":
            local = foreign = False  # until December 2026 apply drew these icons again for each title bar height
        if (local or foreign or legacy_edit) and path.name not in (".profile", ".bash_profile", ".zprofile"):
            alt = Path(name + ".labwc-new")
            if not alt.is_symlink():
                old_alt = snapshot(alt)
                if old_alt != after and (old_alt is None or managed.get(str(alt), [None, None])[1] == old_alt):
                    changes[str(alt)] = [old_alt, after]
                    managed[str(alt)] = [None, after]
            print(f"Kept local file: {path}. Review {alt}")
            continue
        managed[name] = [original, after]
        changes[name] = [before, after]
        alt = name + ".labwc-new"  # a leftover copy from an update that kept this file: no longer needed
        if alt in managed and managed[alt][0] is None and snapshot(Path(alt)) == managed[alt][1]:
            changes[alt] = [managed.pop(alt)[1], None]
    for path, last in OBSOLETE.items():  # remove them unless the user changed them
        snap = snapshot(path) if path.is_file() and not path.is_symlink() else None
        if snap and (snap[0] == last or snap == managed.get(str(path), [None, None])[1]):
            changes[str(path)] = [snap, None]
            managed.pop(str(path), None)
    for name, (original, installed) in list(managed.items()):  # files labwsex no longer ships
        path = Path(name)
        if (original in (None, installed) and ROOT in path.parents and path not in files and not name.endswith(".labwc-new")
                and path.is_file() and not path.is_symlink() and snapshot(path) == installed):
            changes[name] = [installed, None]
            del managed[name]
    for path in (ROOT / "src").rglob("*"):  # sources that moved or no longer exist
        if path not in files and path.is_file() and not path.is_symlink():
            changes[str(path)] = [snapshot(path), None]
            managed.pop(str(path), None)
    manifest = stage / "manifest"
    manifest.write_text(json.dumps(managed, indent=2))
    manifest.chmod(0o600)
    if changes or managed != load(MANIFEST):  # also when only the record changed (adopting an old install)
        changes[str(MANIFEST)] = [snapshot(MANIFEST), snapshot(manifest)]
        transaction(changes)
    if updating and os.getenv("WAYLAND_DISPLAY"):
        if str(ROOT / "rc.xml") in changes:
            subprocess.run(["labwc", "--reconfigure"], check=False)
        if os.getenv("XDG_RUNTIME_DIR") and (str(ROOT / "bin/labwc-shell") in changes or str(ROOT / "rc.xml") in changes or any(outdated_shells())):
            subprocess.run([ROOT / "bin/labwc-msg", "reload-shell"], check=False)
            restart_old_shell()
    window_icons()
    remove_app_changes()
    print(f"Installed {len(changes)} file changes. Recovery data: {STATE}")


def main():
    if os.geteuid() == 0:
        raise ValueError("Run as your normal user.")
    STATE.mkdir(parents=True, exist_ok=True)
    OBJECTS.mkdir(mode=0o700, exist_ok=True)
    with (STATE / "deployment.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if sys.argv[1:] == ["uninstall"]:
            uninstall()
        elif sys.argv[1:] == ["rollback"]:
            rollback()
        elif len(sys.argv) == 5 and sys.argv[1] == "install":
            with tempfile.TemporaryDirectory(dir=STATE) as tmp:
                install(Path(tmp), *(arg == "1" for arg in sys.argv[2:]))
        else:
            raise ValueError("Use install.sh or uninstall.sh.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Deployment failed: {error}")
