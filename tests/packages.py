"""Inspect the package lists with stand-ins. Never call a real package manager."""
import os
from pathlib import Path
import subprocess
import tempfile

script = Path("install.sh").read_text()
section = script[script.index('CORE='):script.index('    OK= MISS=')]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    for manager in ('pacman', 'dnf', 'apt-get'):
        stub = root/manager
        stub.write_text('#!/bin/sh\nexit 0\n')
        stub.chmod(0o755)
        for mode in ('minimal', 'full'):
            cmd = 'PKGS=1 UPD=0\nsay() { :; }\nroot() { :; }\n' + section + ' echo "$LIST"\n fi\nfi\n'
            env = dict(PATH=tmp, MODE=mode)
            packages = set(subprocess.check_output(['/bin/sh','-c',cmd], env=env, text=True).lower().split())
            assert {'labwc','thunar','swaylock','foot'} <= packages
            assert 'bluetui' not in packages
            extras = {'mpv','swayimg','l3afpad','zathura','xarchiver','zip','7zip'}
            if mode == 'full':
                assert extras <= packages
            else:
                assert not packages & extras
        stub.unlink()
    setup = script[script.index('if [ "$UPD" = 1 ]; then MODE=minimal'):script.index('if [ "$PKGS" = 1 ] && [ "$UPD" = 0 ]')]
    assert subprocess.check_output(['/bin/sh','-c',setup+'echo "$MODE"'],env=dict(UPD='1',YES='1',MODE='full'),text=True).strip() == 'minimal'
