"""Offline preliminary compatibility check for an existing set of Qt libraries.

Read ELF metadata only. Does not load, execute or change the supplied files.
"""
import argparse
from pathlib import Path
import re
import struct
import sys

LIBS = {
    "ALLPLAY_QTCAR_GUI_BUILD_ID": "libQtCarGUI.so",
    "ALLPLAY_QTCAR_FRAMEWORK_BUILD_ID": "libQtCarUIFramework.so",
    "ALLPLAY_QTCAR_QTCORE_BUILD_ID": "libQtCore.so",
}


def build_id(path):
    """Read GNU build-id from a bounded PT_NOTE in an x86-64 shared object."""
    with path.open("rb") as f:
        def read_at(offset, size):
            f.seek(offset)
            data = f.read(size)
            if len(data) != size:
                raise ValueError("文件不完整")
            return data

        head = read_at(0, 64)
        if head[:7] != b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HH", head, 16) != (3, 62):
            raise ValueError("需要 x86-64 Linux 动态库")
        table, = struct.unpack_from("<Q", head, 32)
        size, count = struct.unpack_from("<HH", head, 54)
        if size != 56 or not 1 <= count <= 512:
            raise ValueError("ELF 程序头格式不支持")
        for i in range(count):
            kind, _, start, _, _, length, _, _ = struct.unpack("<IIQQQQQQ", read_at(table + size*i, size))
            if kind != 4 or not 0 < length <= 1048576:
                continue
            notes = read_at(start, length)
            pos = 0
            while pos + 12 <= length:
                namesz, descsz, note_type = struct.unpack_from("<III", notes, pos)
                name = pos + 12
                desc = name + ((namesz + 3) & ~3)
                pos = desc + ((descsz + 3) & ~3)
                if pos > length:
                    raise ValueError("ELF 注记不完整")
                if note_type == 3 and namesz == 4 and notes[name:desc] == b"GNU\0":
                    if descsz != 20:
                        raise ValueError("Build ID 长度不匹配")
                    return notes[desc:desc+descsz].hex()
    raise ValueError("未找到 GNU Build ID")


def inspect(directory, profile):
    expected = {}
    for line in profile.read_text(encoding="ascii").splitlines():
        key, _, value = line.partition("=")
        if key not in LIBS or key in expected or not re.fullmatch(r"[a-f0-9]{40}", value):
            raise ValueError("不支持的兼容清单")
        expected[key] = value
    if expected.keys() != LIBS.keys():
        raise ValueError("兼容清单缺少库标识")
    for key, stem in LIBS.items():
        paths = [p for p in directory.glob(stem+"*") if p.is_file() and
                 re.fullmatch(re.escape(stem)+r"(?:\.[0-9]+)*", p.name)]
        if not paths or any(not p.samefile(paths[0]) for p in paths):
            raise ValueError(stem+" 缺失或存在多个版本，请提供同一宿主的一套库")
        if build_id(paths[0]) != expected[key]:
            raise ValueError(stem+" 与所选插件的 Build ID 不匹配")
        print(stem, "标识匹配")


def main():
    parser = argparse.ArgumentParser(description="本地只读检查 AllPlay 与 Qt 宿主的构建标识")
    parser.add_argument("directory", type=Path, help="本地已有的 Qt 库目录")
    default = Path(__file__).resolve().parent / "compatibility/qtcar.buildids"
    if not default.is_file():
        default = Path(__file__).resolve().parents[1] / "cmake/qtcar.buildids"
    parser.add_argument("--profile", type=Path, default=default, help="目标包的 qtcar.buildids 文件")
    args = parser.parse_args()
    try:
        inspect(args.directory, args.profile)
    except (ValueError, OSError, OverflowError) as exc:
        print("无法确认宿主兼容性。", exc, file=sys.stderr)
        return 1
    print("三项标识匹配。文件内容和运行行为仍需验证，修改过的库可能保留原标识。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
