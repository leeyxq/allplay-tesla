"""Freeze only the supervised display in a private, unprivileged Xvfb container.

Run from a clean staged bin directory with ../phone-state empty. The optional
--baseline switch asserts the v0.1.2 behavior for comparison.
"""
import os
from pathlib import Path
import signal
import shutil
import subprocess as sp
import sys
import tempfile
import time


def wait_for(check, timeout):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        value = check()
        if value:
            return value
        time.sleep(0.1)
    raise AssertionError(f"timeout waiting for {check.__name__}")


def workers(status, parent):
    fields = status.read_text().split()
    if len(fields) != 3 or not all(v.isdigit() for v in fields):
        return None
    rx, view, generation = map(int, fields)
    children = Path(f"/proc/{parent}/task/{parent}/children").read_text().split()
    for pid, name in ((rx, "carplay-allplay"), (view, "carplay-view")):
        if pid <= 1 or str(pid) not in children:
            return None
        try:
            if Path(f"/proc/{pid}/comm").read_text().strip() != name:
                return None
        except FileNotFoundError:
            return None
    return rx, view, generation


def painted(pid):
    io = Path(f"/proc/{pid}/io").read_text().splitlines()
    # A new viewer needs the entire cached page, not just idle pulses.
    return any(row.startswith("rchar:") and int(row.split()[1]) >= 1920 * 1080 * 4
               for row in io)


def run(baseline):
    assert Path("/.dockerenv").exists() and os.getuid() != 0
    assert not any(Path("../phone-state").iterdir())
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "status"
        with path.open("wb") as out:
            proc = sp.Popen(["./carplay-supervisor", "--allplay", "--qtcar-native"],
                            stdin=sp.DEVNULL, stdout=out)
            try:
                def current():
                    assert proc.poll() is None
                    return workers(path, proc.pid)

                rx, view, generation = wait_for(current, 6)
                wait_for(lambda: painted(view), 6)
                if not baseline:
                    # Even the fallback relay must not claim an active bundle.
                    env = dict(os.environ, ALLPLAY_LEGACY_RELAY="1")
                    other = sp.run(proc.args, env=env, stdin=sp.DEVNULL, stdout=sp.DEVNULL,
                                   stderr=sp.PIPE, timeout=4)
                    assert other.returncode == 1 and b"media owner" in other.stderr
                time.sleep(4)
                assert current() == (rx, view, generation)
                start = time.monotonic()
                os.kill(view, signal.SIGSTOP)

                def replacement():
                    pair = current()
                    return pair if pair and pair[1] != view else None

                next_rx, next_view, next_gen = wait_for(replacement, 30)
                elapsed = time.monotonic() - start
                assert next_gen == generation + 1
                assert (rx != next_rx) == baseline
                wait_for(lambda: painted(next_view), 6)
                time.sleep(3)
                assert current() == (next_rx, next_view, next_gen)
                print(f"PASS viewer freeze recovered in {elapsed:.2f}s, "
                      f"receiver retained={rx == next_rx}, replacement redrawn")
                if not baseline:
                    def changed(old_view):
                        pair = current()
                        return pair if pair and pair[1] != old_view else None

                    os.kill(next_view, signal.SIGTERM)
                    rx2, view2, gen2 = wait_for(lambda: changed(next_view), 12)
                    assert rx2 == next_rx and gen2 == next_gen + 1
                    wait_for(lambda: painted(view2), 6)
                    os.kill(rx2, signal.SIGTERM)
                    rx3, view3, gen3 = wait_for(lambda: changed(view2), 15)
                    assert rx3 != rx2 and gen3 == gen2 + 1
                    wait_for(lambda: painted(view3), 6)
                    print("PASS exclusive owner, viewer exit, receiver exit")
            finally:
                proc.terminate()
                proc.wait(timeout=8)


if __name__ == "__main__":
    if len(sys.argv) == 5 and sys.argv[1] == "--isolated":
        if not Path("/.dockerenv").exists() or os.getuid() == 0:
            sys.exit(77)
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            (root / "phone-state").mkdir()
            (root / "bin").mkdir()
            for exe, name in zip(sys.argv[2:], ("carplay-supervisor", "carplay-allplay", "carplay-view")):
                shutil.copy(exe, root / "bin" / name)
            os.chdir(root / "bin")
            os.environ.update(ALLPLAY_MIC="off", ALLPLAY_RENDER="software",
                              ALLPLAY_ROOTD_SOCK=str(root / "absent.sock"))
            run(False)
    else:
        run("--baseline" in sys.argv[1:])
