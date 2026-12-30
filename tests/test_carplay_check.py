"""Exercise matching, ambiguous and truncated library metadata without any firmware."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
from unittest import TestCase, main

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from check_carplay_host import inspect, LIBS, build_id


def fixture(identifier):
    data = bytearray(64)
    data[:7] = b'\x7fELF\x02\x01\x01'
    struct.pack_into('<HH', data, 16, 3, 62)
    struct.pack_into('<Q', data, 32, 64)
    struct.pack_into('<HH', data, 54, 56, 1)
    note = struct.pack('<III',4,20,3) + b'GNU\0' + bytes.fromhex(identifier)
    data += struct.pack('<IIQQQQQQ',4,4,120,0,0,len(note),len(note),4) + note
    return data


class HostCheck(TestCase):
    def test_profiles(self):
        with TemporaryDirectory() as tmp, redirect_stdout(StringIO()):
            d = Path(tmp)
            a,b = (ROOT/'cmake/qtcar.buildids', ROOT/'cmake/2026.2.11/qtcar.buildids')
            for profile,other in ((a,b),(b,a)):
                for line in profile.read_text().splitlines():
                    key,identifier=line.split('=')
                    p=d/(LIBS[key]+'.1')
                    p.write_bytes(fixture(identifier))
                    before=p.read_bytes()
                    self.assertEqual(build_id(p), identifier)
                    self.assertEqual(before,p.read_bytes())
                inspect(d,profile)
                with self.assertRaises(ValueError):
                    inspect(d,other)
            extra=d/'libQtCarGUI.so.2'
            extra.write_bytes((d/'libQtCarGUI.so.1').read_bytes())
            with self.assertRaises(ValueError):
                inspect(d,profile)
            extra.write_bytes(b'incomplete')
            with self.assertRaises(ValueError):
                build_id(extra)


if __name__=='__main__':
    main()
