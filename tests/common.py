"""What several tests share: waiting for something and closing programs."""
import subprocess
import time


def wait(test, what='the desktop', seconds=10):
    end = time.monotonic()+seconds
    while time.monotonic() < end:
        if test():
            return
        time.sleep(.02)
    raise AssertionError(f'Timed out waiting for {what}')


def stop(*programs):
    for p in programs:
        if p and p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=4)
            except subprocess.TimeoutExpired:
                p.kill()
