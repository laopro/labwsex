"""Verify that only opted-in desktop IDs run, without a compositor."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    cfg = root / ".config/labwc"
    apps = root / ".local/share/applications"
    apps.mkdir(parents=True)
    cfg.mkdir(parents=True)
    marker = root / "launches"
    stub = root / "sample"
    stub.write_text(f'#!/bin/sh\necho yes >> "{marker}"\n')
    stub.chmod(0o700)
    (apps / "sample.desktop").write_text(f"[Desktop Entry]\nType=Application\nName=Sample\nExec={stub}\n")
    env = dict(PATH=os.environ["PATH"], HOME=temp, XDG_DATA_DIRS=str(root / "empty"), GIO_USE_VFS="local")
    def launch():
        subprocess.run([binary, "--startup"], env=env, check=True, timeout=5)
    launch()
    assert not marker.exists()
    (cfg / "settings.ini").write_text("[startup]\napps=missing.desktop;sample.desktop;sample.desktop;bad/path;\n")
    launch()
    for _ in range(100):
        if marker.exists():
            break
        time.sleep(.01)
    time.sleep(.1)
    assert marker.read_text() == "yes\n"
