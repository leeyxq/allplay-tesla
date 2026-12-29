"""Read Qt headers and libraries through a single SSH connection. Inspect ELF on macOS only."""
import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from datetime import datetime

ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "cmake/qtcar.buildids"
PLUGIN = ROOT / "dist/allplay-tesla/apps/AllPlayView/libAllPlayView.so"
IDS = {"QtCore": "QTCORE", "QtCarGUI": "GUI", "QtCarUIFramework": "FRAMEWORK"}
LIBS = tuple(IDS) + ("QtGui", "QtNetwork", "QtDBus", "QtXml", "QtCarVAPI", "QtCarUtils")
LIMIT = 768 * 1024 * 1024

# Only fixed paths and POSIX shell builtins plus tar. No remote temp file,
# privilege change, package manager, service control, or user-supplied shell text.
REMOTE = """set -eu
cd /
set --
for root in usr/include/qt4 usr/include/x86_64-linux-gnu/qt4 usr/local/include/qt4 opt/qt4/include opt/Qt-4.8.7/include usr/local/Trolltech/Qt-4.8.7/include usr/tesla/UI/include usr/include; do
    [ -d "$root/QtCore" ] || continue
    for module in QtCore QtGui QtNetwork QtDBus QtXml; do
        if [ -d "$root/$module" ]; then set -- "$@" "$root/$module"; fi
    done
    break
done
for name in LIBRARY_NAMES; do
    case "$name" in QtCar*) ver=1 ;; *) ver=4 ;; esac
    for dir in usr/tesla/UI/lib usr/lib usr/lib/x86_64-linux-gnu usr/lib64 usr/lib/qt4/lib usr/local/lib opt/qt4/lib lib lib64; do
        for path in "$dir/lib$name.so.$ver" "$dir/lib$name.so.$ver".* "$dir/lib$name.so"; do
            if [ -f "$path" ] && [ -r "$path" ]; then
                set -- "$@" "$path"
                break 2
            fi
        done
    done
done
[ "$#" -gt 0 ] || { echo 'No readable Qt files at known paths' >&2; exit 4; }
exec tar -chf - "$@"
""".replace("LIBRARY_NAMES", " ".join(LIBS))


def fetch(command, dest):
    # Spool locally so SSH failure or a truncated stream cannot yield a successful report.
    with tempfile.TemporaryFile(dir=dest) as archive:
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
            try:
                proc.stdin.write(REMOTE.encode())
                proc.stdin.close()
                for block in iter(lambda: proc.stdout.read(1024 * 1024), b""):
                    if archive.tell() + len(block) > LIMIT:
                        raise ValueError("传输超出 768 MiB 限制")
                    archive.write(block)
            except BaseException:
                proc.kill()
                raise
            if proc.wait():
                raise ValueError("SSH 或远端 tar 失败，检查 SSH 配置、读取权限及 tar 支持")
        if archive.tell() < 1024:
            raise ValueError("归档不完整")
        archive.seek(-1024, 2)
        if archive.read() != bytes(1024):
            raise ValueError("归档缺少结束标记")
        archive.seek(0)
        unpack(archive, dest)


def unpack(stream, dest):
    records = []
    total = 0
    with tarfile.open(fileobj=stream, mode="r:") as archive:
        for entry in archive:
            path = PurePosixPath(entry.name)
            if path.is_absolute() or ".." in path.parts or any(ord(c) < 32 for c in entry.name):
                raise ValueError("归档路径不合法")
            if entry.isdir():
                continue
            if not entry.isfile() or entry.size < 0 or entry.issparse():
                raise ValueError("拒绝非普通文件 " + entry.name)
            match = re.fullmatch(r"lib(Qt\w+)\.so(?:\.\d+)*", path.name)
            if match and match[1] in LIBS:
                target = dest / "lib" / path.name
            elif "include" in path.parts:
                idx = next((i for i, part in enumerate(path.parts)
                            if part in ("QtCore", "QtGui", "QtNetwork", "QtDBus", "QtXml")), None)
                if idx is None or path.suffix not in ("", ".h", ".hpp", ".inc", ".inl"):
                    continue
                target = dest / "include" / Path(*path.parts[idx:])
            else:
                raise ValueError("意外的文件 " + entry.name)
            total += entry.size
            if total > LIMIT or len(records) >= 20000:
                raise ValueError("归档超过限制")
            target.parent.mkdir(parents=True, exist_ok=True)
            digest = hashlib.sha256()
            with archive.extractfile(entry) as source, target.open("xb") as out:
                for block in iter(lambda: source.read(1024 * 1024), b""):
                    out.write(block)
                    digest.update(block)
                if out.tell() != entry.size:
                    raise ValueError("文件不完整 " + path.name)
            records.append(f"{digest.hexdigest()}\t{target.relative_to(dest)}\t/{path}")
    if not records:
        raise ValueError("没有匹配的文件")
    (dest / "manifest.tsv").write_text("sha256\tlocal\tsource\n" + "\n".join(records) + "\n")


def check_manifest(dest):
    dest = dest.resolve()
    rows = (dest / "manifest.tsv").read_text().splitlines()
    if len(rows) < 2:
        raise ValueError("清单为空")
    for row in rows[1:]:
        expected, name, _ = row.split("\t")
        path = (dest / name).resolve()
        if dest not in path.parents or not path.is_file():
            raise ValueError("快照路径异常或文件缺失：" + name)
        sha = hashlib.sha256()
        with path.open("rb") as f:
            for block in iter(lambda: f.read(1024 * 1024), b""):
                sha.update(block)
        if sha.hexdigest() != expected:
            raise ValueError("快照文件校验失败：" + name)


def inspect(tool, path):
    result = subprocess.run([tool, "-W", "-h", "-n", "--dyn-syms", str(path.resolve())],
                            capture_output=True, env=dict(os.environ, LC_ALL="C"),
                            text=True, errors="replace", timeout=60)
    if result.returncode:
        raise ValueError(f"{path.name} 无法解析 ELF")
    data = result.stdout
    arch = re.search(r"Machine:\s*([^\n]+)", data)
    bid = re.search(r"Build ID:\s*([0-9a-fA-F]+)", data)
    imports, exports = set(), set()
    for line in data.splitlines():
        row = line.split()
        if len(row) < 8 or not row[0].endswith(":") or row[4] not in ("GLOBAL", "WEAK"):
            continue
        name = row[7]
        if row[6] != "UND":
            if row[5] in ("DEFAULT", "PROTECTED"):
                exports.add(name.replace("@@", "@"))
                if "@@" in name:
                    exports.add(name.split("@")[0])
        elif row[4] == "GLOBAL" and "@" not in name and not re.match(r"^X[A-Z]", name):
            imports.add(name)
    return arch[1] if arch else "unknown", bid[1].lower() if bid else "", imports, exports


def verify(dest, plugin):
    check_manifest(dest)
    tool = next((shutil.which(t) for t in ("x86_64-linux-musl-readelf", "greadelf",
                                            "readelf", "llvm-readelf") if shutil.which(t)), None)
    lines = ["AllPlay / CN 2026.26.200.11 / Qt 4.8.7 静态检查"]
    expected = dict(line.split("=") for line in PROFILE.read_text().splitlines() if line)
    exports = set()
    incomplete = mismatch = False
    headers = dest / "include/QtCore"
    if not (headers / "qglobal.h").is_file():
        lines.append("未取得 Qt 开发头文件，无法核对头文件版本。")
        incomplete = True
    else:
        version = re.search(r'#\s*define\s+QT_VERSION_STR\s+"([^"]+)"',
                            (headers / "qglobal.h").read_text(errors="replace"))
        lines.append("Qt 头文件版本 " + (version[1] if version else "未知"))
        mismatch |= bool(version and version[1] != "4.8.7")
        incomplete |= not version
        for name in ("QObject", "qglobal.h", "qconfig.h"):
            local = ROOT / "build/deps/usr/include/qt4/QtCore" / name
            if not (headers / name).is_file():
                lines.append("缺少 QtCore/" + name)
                incomplete = True
            elif local.is_file():
                same = local.read_bytes() == (headers / name).read_bytes()
                lines.append(name + (" 与构建头文件一致" if same else " 和构建头文件内容有差异，需复核"))
                incomplete |= not same
    if not tool:
        lines.append("缺少 readelf，安装 GNU binutils 后用 --offline 复查。")
        incomplete = True
    for name in LIBS:
        libs = sorted((dest / "lib").glob("lib" + name + ".so*"))
        if not libs:
            lines.append(name + " 未取得")
            incomplete |= name in IDS
            continue
        if not tool:
            continue
        try:
            arch, bid, _, provided = inspect(tool, libs[0])
        except ValueError as err:
            lines.append(str(err))
            incomplete = True
            continue
        exports.update(provided)
        mismatch |= not re.search("x86-64|x86_64", arch, re.I)
        status = ""
        if name in IDS:
            ref = expected["ALLPLAY_QTCAR_" + IDS[name] + "_BUILD_ID"]
            status = " 匹配" if bid == ref else " 预期 " + ref
            mismatch |= bool(bid and bid != ref)
            incomplete |= not bid
        lines.append(f"{name} {arch} Build ID {bid or '未知'}{status}")
    if tool and plugin.is_file():
        arch, _, required, _ = inspect(tool, plugin)
        mismatch |= not re.search("x86-64|x86_64", arch, re.I)
        lines.append("插件 " + str(plugin))
        binary = plugin.read_bytes()
        if not all(v.encode() in binary for v in expected.values()):
            lines.append("插件未包含默认配置全部 Build ID，请确认构建版本。")
            incomplete = True
        missing = sorted(required - exports)
        lines.append(f"未版本化强导入（排除 X11）共 {len(required)} 项，采集库未覆盖 {len(missing)} 项")
        incomplete |= bool(missing) or not required
        lines.extend("  " + n for n in missing)
    elif not plugin.is_file():
        lines.append("未找到待核对的插件 " + str(plugin))
        incomplete = True
    lines.append("缺失符号可能由 QtCar 主程序或其他库提供。静态检查不能保证 ABI 或实车稳定性。")
    lines.append("结果：" + ("检测到版本或架构不匹配" if mismatch else
                           "信息不完整或有差异，请复核" if incomplete else "所检查项目匹配"))
    report = dest / "report.txt"
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(line for line in lines if not line.startswith("  ")))
    print("报告", report)
    return 2 if mismatch else 3 if incomplete else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", nargs="?", help="SSH 配置别名或 user@host")
    parser.add_argument("-p", "--port", type=int)
    parser.add_argument("-i", "--identity", type=Path)
    parser.add_argument("--offline", type=Path, help="仅复查已有快照，不连接 SSH")
    parser.add_argument("--plugin", type=Path, default=PLUGIN)
    args = parser.parse_args()
    os.umask(0o077)
    if args.offline:
        if args.host or args.port is not None or args.identity or not (args.offline / "manifest.tsv").is_file():
            parser.error("--offline 需要已有快照目录，不接受 SSH 参数")
        return verify(args.offline.resolve(), args.plugin)
    host = args.host or input("SSH 别名或 user@host：").strip()
    if not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.:@%+-]*", host):
        parser.error("请用 SSH 配置别名或 user@host，端口用 -p 指定")
    cmd = ["ssh", "-T", "-a", "-x", "-oClearAllForwardings=yes", "-oConnectTimeout=12",
           "-oServerAliveInterval=15", "-oServerAliveCountMax=3", "-oPermitLocalCommand=no"]
    if args.port is not None:
        if not 1 <= args.port <= 65535:
            parser.error("端口无效")
        cmd += ["-p", str(args.port)]
    if args.identity:
        cmd += ["-i", str(args.identity.expanduser())]
    base = ROOT / "build/qt-snapshots"
    base.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base) as tmp:
        snapshot = Path(tmp) / "snapshot"
        snapshot.mkdir()
        print("开始读取 Qt 文件，按 Ctrl+C 可取消。", flush=True)
        fetch(cmd + [host, "sh -s"], snapshot)
        dest = base / (datetime.now().strftime("%Y%m%d-%H%M%S-") + Path(tmp).name[-6:])
        snapshot.rename(dest)
    print("已保存", dest)
    return verify(dest, args.plugin)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, EOFError, subprocess.TimeoutExpired, tarfile.TarError) as error:
        sys.exit(f"执行失败：{error}")
