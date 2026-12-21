"""Exercise the real GIO trash and launcher inside a temporary home."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    env = dict(HOME=tmp, PATH=os.environ['PATH'], XDG_DATA_HOME=tmp+'/data',
               XDG_CONFIG_HOME=tmp+'/config', GIO_USE_VFS='local', LC_ALL='C.UTF-8')
    def run(*args, check=True):
        return subprocess.run(args, env=env, check=check).returncode
    docs = home / "My Documents"
    docs.mkdir()
    (home / "config").mkdir()
    (home / "config/user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/My Documents"\n')
    folder = docs / "Café"
    folder.mkdir()
    target = folder / "café notes.txt"
    target.touch()
    (folder / ".café-hidden").touch()
    (folder / "café-link").symlink_to(docs)
    def find(term):
        return subprocess.check_output([binary, "--find", term], env=env, text=True).splitlines()
    assert find("CAFÉ") == ["D"+str(folder), "F"+str(target)]
    assert not find("c")
    assert not find("$(touch hacked)")
    def trash(path, contents):
        path.write_text(contents)
        stat = path.stat()
        run('gio', 'trash', '--', path)
        assert not path.exists()
        return path, f'{stat.st_dev}-{stat.st_ino}'
    file = home / 'mi foto #1 % á.txt'
    old = trash(file, 'old')
    new = trash(file, 'new')
    other = trash(home / 'line\nbreak', 'other')
    file.write_text('keep')
    assert run(binary, '--restore-trash', *new, check=False)
    assert file.read_text() == 'keep'
    file.unlink()
    run(binary, '--restore-trash', *new, *other)
    assert file.read_text() == 'new' and other[0].read_text() == 'other'
    file.unlink()
    run(binary, '--restore-trash', *old)
    assert file.read_text() == 'old'
    cfg = home/'config'
    cfg.mkdir(exist_ok=True)
    apps = home/'data/applications'
    apps.mkdir(parents=True)
    (apps/'test.desktop').write_text('[Desktop Entry]\nType=Application\nName=Test\nExec=/usr/bin/touch '+tmp+'/opened %f\nMimeType=inode/directory;\n')
    (cfg/'labwc-mimeapps.list').write_text('[Default Applications]\ninode/directory=test.desktop;\n')
    run('sh','config/labwc/files')
    import time
    for _ in range(100):
        if (home/'opened').exists(): break
        time.sleep(.01)
    assert (home/'opened').exists()
