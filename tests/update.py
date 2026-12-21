"""Test the installed CLI against a local Git remote, without installing anything."""
import os
from pathlib import Path
import subprocess
import tempfile

cli = Path("bin/labwsex").resolve()
with tempfile.TemporaryDirectory() as tmp:
    home = Path(tmp)
    repo = home / ".local/share/labwc-ligero/repo"
    remote = home / "remote"
    remote.mkdir()
    env = dict(HOME=tmp, PATH=os.environ["PATH"], GIT_CONFIG_NOSYSTEM="1",
               GIT_ALLOW_PROTOCOL="file", LC_ALL="C")
    def git(*args, cwd=remote):
        return subprocess.check_output(["git", *args], cwd=cwd, env=env, text=True).strip()
    def run(*args, answer=""):
        return subprocess.check_output(["sh", cli, *args], env=env, input=answer, text=True)
    git("init", "-q", "-b", "main")
    git("config", "user.name", "Test")
    git("config", "user.email", "test@example.invalid")
    git("config", "--global", f"url.{remote.as_uri()}.insteadOf", "https://github.com/laopro/labwsex")
    (remote/"install.sh").write_text('test "$1" = --update && cd "$(dirname "$0")" && git rev-parse HEAD > ../installed\n')
    git("add", ".")
    git("commit", "-qm", "first")
    git("clone", "-q", str(remote), str(repo))
    (repo.parent/"installed").write_text(git("rev-parse","HEAD"))
    assert "up to date" in run("check")
    git("commit", "--allow-empty", "-qm", "Fix Start")
    assert "Fix Start" in run("check")
    run("check", "--interactive", answer="n\n")
    assert git("log","-1","--format=%s",cwd=repo) == "first"
    run("check", "--interactive", answer="y\n")
    assert "up to date" in run("check")
    git("commit", "--allow-empty", "-qm", "Next")
    run("update")
    assert git("log","-1","--format=%s",cwd=repo) == "Next"
    git("reset", "--hard", "HEAD~1")
    assert "ahead" in run("update")
    assert git("log","-1","--format=%s",cwd=repo) == "Next"
