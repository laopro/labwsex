"""End-to-end tests without package installs, system services or a live session."""
import os
import re
from xml.etree import ElementTree
from pathlib import Path
import subprocess
import tempfile
import shutil

with tempfile.TemporaryDirectory(prefix="labwsex test ") as tmp:
    home = Path(tmp)/"user"
    home.mkdir()
    env = dict(HOME=str(home), PATH=os.environ["PATH"], LC_ALL="C.UTF-8")
    work = Path(tmp)/"package"
    work.mkdir()
    for name in ["config", "themes", "fonts", "applications", "bin", "src", "system"]:
        shutil.copytree(name, work/name)
    for name in ["install.sh","uninstall.sh","RELEASE"]:
        shutil.copy(name, work/name)
    def run(script="install.sh", *args, success=True):
        out = subprocess.run(["sh", script, "--no-packages", "--no-system", *args], cwd=work, env=env)
        assert (out.returncode == 0) == success
    root = home/".config/labwc"
    root.mkdir(parents=True)
    custom = root/"settings.ini"
    custom.write_text("[bar]\nwindow_thumbnails=false\nheight=29\ncompact=true\n[touchpad]\nmac_clicks=true\n[mouse]\nspeed=0.3\nnatural_scroll=true\n"
        "[mouse:Remote & Mouse (Absolute)]\nown=true\nleft_handed=true\nscroll=1.5\n[mouse:Unused]\nown=false\nspeed=1\n")
    mime = root.parent/"labwc-mimeapps.list"
    mime.write_text("[Default Applications]\ninode/directory=custom.desktop;\n")
    original = root/"files"
    original.write_text("old\n")
    run()
    assert all(s in (root/"rc.xml").read_text() for s in ("<tap>no</tap>", "<clickMethod>clickfinger</clickMethod>"))
    # one mouse with its own settings: the rest come from all mice
    assert '<device category="Remote &amp; Mouse (Absolute)"><accelProfile>flat</accelProfile><pointerSpeed>0.30</pointerSpeed><naturalScroll>yes' \
           '</naturalScroll><leftHanded>yes</leftHanded><scrollFactor>1.50</scrollFactor></device>\n  </libinput>' in (root/"rc.xml").read_text()
    assert "Unused" not in (root/"rc.xml").read_text()
    # a taskbar of any height, from before: now only the two sizes of Windows 10
    assert custom.read_text().startswith("[bar]\nwindow_thumbnails=false\nsmall=true\n[touchpad]"), custom.read_text()
    assert 'bottom="30"' in (root/"rc.xml").read_text() and "<name>Selawik</name><size>9</size>" in (root/"rc.xml").read_text()
    assert (home/".local/share/fonts/labwsex/selawk.ttf").read_bytes() == Path("fonts/selawk.ttf").read_bytes() and (root/"icons/pin-symbolic.svg").is_file()
    assert (root/"VERSION").read_bytes() == (work/"RELEASE").read_bytes()
    theme = home/".local/share/themes/labwsex"
    gtk = home/".config/gtk-4.0/gtk.css"
    assert not theme.exists() and not gtk.exists() and not (home/".config/gtk-3.0").exists()  # GTK belongs to the user
    icons = home/".local/share/icons/Win"  # small window icons: also written on install
    assert "labwsex title bar" in (icons/"index.theme").read_text() and list((icons/"apps").glob("*.png"))
    # Legacy source files with no manifest must update, while unknown personal files stay safe.
    state=home/".local/share/labwc-ligero"
    saved = (state/"managed.json").read_bytes()
    (state/"managed.json").unlink()
    shutil.rmtree(icons)
    # an old install: Alt+Tab look from before, the user's own line in it, and a script that is no longer shipped
    look = root/"themerc-override"
    look.write_text(look.read_text().replace("item.icon.size: 31", "item.icon.size: 24") + "menu.border.width: 7\n")
    (state/"installed.sha").write_text(f"{'0'*64}  {look}\n")
    shipped = subprocess.run(["git", "show", "7c2621b:config/labwc/panel"], capture_output=True).stdout
    (root/"panel").write_bytes(shipped)
    (root/"osd").write_text("my own script\n")
    # accessibility and receiving files by Bluetooth used to be off in labwc
    blocks = [home/f".config/systemd/user/{name}.service.d/no-labwc.conf" for name in ("obex", "at-spi-dbus-bus")]
    for block in blocks:
        assert not block.exists()
        block.parent.mkdir()
        block.write_text("""[Service]
# no arrancar dentro de labwc (lo usa KDE)
ExecCondition=/bin/sh -c 'case "$XDG_CURRENT_DESKTOP" in labwc*) exit 1;; esac'
""")
    with (root/"environment").open("a") as f:
        f.write("NO_AT_BRIDGE=1\nGTK_A11Y=none\nMINE=1\n")
    # the GTK theme it used to have, next to the user's own style
    (theme/"gtk-3.0").mkdir(parents=True)
    (theme/"gtk-3.0/gtk.css").write_text("old\n")
    (theme/"accent.css").write_text("old\n")
    gtk.parent.mkdir()
    gtk.write_text(f'@import "colors.css";\n\n@import url("file://{theme}/accent.css"); /* labwsex */\n')
    run("install.sh", "--update")
    assert not any(block.exists() for block in blocks)
    assert "MINE=1" in (root/"environment").read_text() and not re.search("BRIDGE|A11Y", (root/"environment").read_text())
    # KDE's Qt plugin only where it is installed
    plugin = any(Path("/usr").glob("lib*/**/qt6/plugins/platformthemes/KDEPlasmaPlatformTheme6.so"))
    assert ("QT_QPA_PLATFORMTHEME=" + ("kde" if plugin else "xdgdesktopportal")) in (root/"environment").read_text().splitlines()
    assert not theme.exists() and gtk.read_text() == '@import "colors.css";\n'
    assert (icons/"index.theme").is_file()
    assert "active.border.color: #0078d4\n" in look.read_text() # the accent color, in Alt+Tab
    assert "item.icon.size: 31" in look.read_text() and "menu.border.width: 7" in look.read_text()
    assert not shipped or not (root/"panel").exists()
    assert (root/"osd").read_text() == "my own script\n"
    (state/"installed.sha").unlink()
    assert (state/"managed.json").is_file()
    assert not list(root.glob("*.labwc-new"))  # files it installed itself are not "local edits"
    (state/"managed.json").write_bytes(saved)  # back to the normal record for the rest of the test
    # Update Alt+Tab in a locally customized rc.xml without replacing its other settings.
    rc = root/"rc.xml"
    text = rc.read_text().replace('preview="no" outlines="no"', 'preview="yes" outlines="yes"')
    text = text.replace('</keyboard>', '  <keybind key="W-period"><action name="Execute" command="/x/bin/labwc-msg emoji"/></keybind>\n'
                        '  <keybind key="W-semicolon"><action name="Execute" command="my-own-command"/></keybind>\n</keyboard>')  # the emoji panel is gone
    text = text.replace('labwc-msg up"', 'panel up"').replace("/bin/panel", "/panel").replace('key="XF86Launch8"', 'key="W-C-A-Up"')  # before the bar did it
    text = "".join(line for line in text.splitlines(True) if "labwsex bar" not in line and "XF86Launch7" not in line and "XF86Launch5" not in line)
    text = "".join(line for line in text.splitlines(True) if "close-window" not in line).replace('key="XF86Launch6"', 'key="A-q" overrideInhibition="yes"')  # Alt+F4 moved by the user, from before the bar did it
    text = text.replace('</labwc_config>', '  <theme>personal-theme</theme>\n</labwc_config>')
    text = re.sub(r'(key="(?:A-S|W)-Tab"[^>]*>)<action name="Execute"[^>]*/>', r'\1', text)  # only Alt+Tab told the bar
    text = "".join(line for line in text.splitlines(True) if 'key="W-S-Tab"' not in line)
    text = text.replace('</keyboard>', '<!-- mis-atajos: inicio (Settings > Shortcuts) -->\n<keybind key="W-S-Tab"><action name="Execute" command="/x/labwc-msg alttab"/></keybind>\n'
                        '<keybind key="A-Tab"></keybind>\n<!-- mis-atajos: fin -->\n</keyboard>')
    rc.write_text(text)
    (root/"src/emoji.py").write_text("old\n")
    button = home/".themes/Win/openbox-3/max.xbm"
    button.write_text("drawn by an older apply for another height\n")
    (root/"src/bar.c").write_text("old flat layout\n")  # sources that moved to folders must not stay behind
    run("install.sh", "--update")
    assert button.read_bytes() == Path("themes/Win/openbox-3/max.xbm").read_bytes()
    assert not (root/"src/bar.c").exists() and not (root/"src/emoji.py").exists() and (root/"src/bar/bar.c").is_file()
    updated_rc = rc.read_text()
    assert 'preview="no" outlines="no"' in updated_rc
    assert '<theme>personal-theme</theme>' in updated_rc
    assert 'W-period' not in updated_rc and 'emoji' not in updated_rc
    assert updated_rc.count('key="W-semicolon"') == 1 and 'my-own-command' in updated_rc
    ElementTree.fromstring(updated_rc)
    assert 'labwc-msg up"' in updated_rc and "/panel" not in updated_rc and "W-C-A-Up" not in updated_rc
    assert re.search(r'key="A-q" overrideInhibition="yes"><action name="Execute" command="[^"]+/bin/labwc-msg close-window"/></keybind>\n *<keybind key="XF86Launch6"><action name="ForEach">', updated_rc)
    assert updated_rc.count("labwc-msg alttab") == 4
    assert updated_rc.count('key="W-S-Tab"') == 1 and "mis-atajos" not in updated_rc  # it was in the block of an older version
    assert updated_rc.count("close-window") == 1 and updated_rc.count("labwc-msg shutdown") == 1
    assert updated_rc.count("XF86Launch5") == 1 and updated_rc.count("XF86Launch7") == 1 and updated_rc.count("XF86Launch8") == 1 and updated_rc.count("<!-- labwsex bar -->") == 1
    assert not (root/"rc.xml.labwc-new").exists()
    # An entry left by an older version, unknown to the record, must not keep calling a command that is gone.
    # Win+I written the old way becomes the new one, and a key the user already uses is left alone.
    entry = home/".local/share/applications/labwc-energia.desktop"
    entry.write_text(f"[Desktop Entry]\nName=Power\nExec={root}/bin/labwc-msg power\n")
    rc.write_text(re.sub(r' *<keybind key="W-[xi]">.*\n', "", rc.read_text()).replace("</keyboard>",
        '<keybind key="W-x"><action name="Execute" command="mine"/></keybind>\n'
        '<keybind key="W-i"><query identifier="labwc-settings"/></keybind>\n</keyboard>', 1))
    run("install.sh", "--update")
    assert "labwc-msg shutdown" in entry.read_text() and not Path(f"{entry}.labwc-new").exists()
    text = rc.read_text()
    ElementTree.fromstring(text)
    assert 'command="mine"' in text and "labwc-msg start-menu" not in text and "labwc-msg settings\"" in text
    before = original.read_bytes()
    assert before != b"old\n"
    assert (root/"bin/labwc-shell").is_file()
    (root/"lock").write_text("private")
    (work/"config/labwc/files").write_text("new\n")
    (work/"config/labwc/shot.sh").unlink()  # no longer shipped
    (work/"config/labwc/lock").write_text("changed")
    run("install.sh", "--update")
    assert original.read_text() == "new\n" and not (root/"shot.sh").exists()
    assert (root/"lock").read_text() == "private"
    assert (root/"lock.labwc-new").read_text() == "changed"
    (work/"src/Makefile").write_text("all:\n\tfalse\n")
    run("install.sh", "--update", success=False)
    assert original.read_text() == "new\n"
    run("install.sh", "--rollback")
    assert original.read_bytes() == before
    assert not (root/"lock.labwc-new").exists()
    run("uninstall.sh")
    assert not (root/"bin/labwc-shell").exists()
    assert not icons.exists() and gtk.is_file()
    assert original.read_text() == "old\n"
    assert (root/"lock").read_text() == "private"
    assert 'custom.desktop' in mime.read_text()
    assert 'window_thumbnails=false' in custom.read_text()
