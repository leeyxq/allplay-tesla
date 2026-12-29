"""Mac-side tests. The local shell sees only a temporary fixture, never an SSH host."""
import io
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import qt_snapshot as qt


class SnapshotTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.dest = self.root / "out"
        self.dest.mkdir()
        self.lib = self.root / "usr/lib"
        self.lib.mkdir(parents=True)
        self.shell = qt.REMOTE.replace("cd /\n", 'cd "$1"\n')
        self.assertNotEqual(self.shell, qt.REMOTE)

    def copy(self):
        with patch.object(qt, "REMOTE", self.shell):
            qt.fetch(["sh", "-s", "--", str(self.root)], self.dest)

    def test_headers_and_symlink(self):
        headers = self.root / "usr/include/qt4/QtCore"
        headers.mkdir(parents=True)
        (headers / "QObject").write_text('#include "qobject.h"')
        (headers / "qglobal.h").write_text('#define QT_VERSION_STR "4.8.7"')
        (self.lib / "libQtCore.so.4.8.7").write_bytes(b"fixture")
        (self.lib / "libQtCore.so.4").symlink_to("libQtCore.so.4.8.7")
        (self.lib / "libOther.so").touch()
        self.copy()
        file = self.dest / "lib/libQtCore.so.4"
        self.assertTrue((self.dest / "include/QtCore/QObject").exists())
        self.assertEqual(file.read_bytes(), b"fixture")
        self.assertFalse(file.is_symlink())
        self.assertEqual(len(list(file.parent.iterdir())), 1)
        qt.check_manifest(self.dest)
        file.write_text("changed")
        with self.assertRaises(ValueError):
            qt.check_manifest(self.dest)

    def test_runtime_only(self):
        (self.lib / "libQtCarGUI.so.1.0.0").write_bytes(b"fixture")
        self.copy()
        self.assertTrue((self.dest / "lib/libQtCarGUI.so.1.0.0").is_file())
        self.assertFalse((self.dest / "include").exists())

    def test_transfer_failure(self):
        with self.assertRaises(ValueError):
            qt.fetch(["sh", "-c", "cat >/dev/null; exit 1"], self.dest)
        self.assertFalse(list(self.dest.iterdir()))

    def test_unsafe_archive(self):
        for name in ("/libQtCore.so", "../libQtCore.so"):
            stream = io.BytesIO()
            with tarfile.open(fileobj=stream, mode="w") as f:
                f.addfile(tarfile.TarInfo(name))
            stream.seek(0)
            with self.assertRaises(ValueError):
                qt.unpack(stream, self.dest)

    def test_offline(self):
        (self.lib / "libQtCore.so.4").write_bytes(b"fixture")
        self.copy()
        with patch.object(sys, "argv", ["snapshot", "--offline", str(self.dest)]), \
             patch.object(qt, "fetch", side_effect=AssertionError("unexpected SSH")), \
             patch.object(qt, "inspect", return_value=("X86-64", "abcd", set(), set())), \
             patch.object(qt.shutil, "which", return_value="readelf"), \
             patch("builtins.print"):
            self.assertEqual(qt.main(), 2)
        self.assertIn("不匹配", (self.dest / "report.txt").read_text())


if __name__ == "__main__":
    unittest.main()
