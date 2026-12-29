"""The static page must remain live, redrawable and backward compatible."""
import os
import subprocess as sp
import sys
import tempfile
from pathlib import Path


def exercise(enabled):
    env = dict(os.environ, ALLPLAY_RENDER="software", ALLPLAY_MIC="off",
               ALLPLAY_RAW_TIMING="1", ALLPLAY_IDLE_PULSE=str(int(enabled)))
    with tempfile.TemporaryDirectory() as tmp:
        env["ALLPLAY_ROOTD_SOCK"] = str(Path(tmp) / "unused.sock")
        with sp.Popen([sys.argv[1]], env=env, stdin=sp.PIPE, stdout=sp.PIPE, cwd=tmp) as rx:
            try:
                header = rx.stdout.read(4)
                assert len(header) == 4 and int.from_bytes(header[:2], "little") == 1920
                size = 1920 * 1080 * 4
                image = rx.stdout.read(size)
                assert len(image) == size
                if enabled:
                    assert rx.stdout.read(4) == bytes(4)
                    rx.stdin.write(b"cancel 0 0\nredraw 0 0\n")
                    rx.stdin.flush()
                assert rx.stdout.read(4) == header
                assert rx.stdout.read(size) == image
            finally:
                rx.terminate()
                rx.wait(timeout=4)


exercise(True)
exercise(False)
