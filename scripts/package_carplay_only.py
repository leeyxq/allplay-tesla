"""Ship only the tested hosted profile and licenses. Never copy a legacy dist tree."""
from hashlib import sha256
from pathlib import Path
from tarfile import open as archive

repo = Path(__file__).resolve().parents[1]
dist = repo / 'dist' / 'carplay-only'
payload = (
    'bin/allplay-rootd', 'bin/allplay-usb', 'bin/carplay-allplay', 'bin/carplay-supervisor',
    'bin/carplay-view', 'apps/AllPlayView/app.conf', 'apps/AllPlayView/allplay.png',
    'apps/AllPlayView/libAllPlayView.so', 'compatibility/qtcar.layout',
    'compatibility/qtcar.buildids', 'CARPLAY_ONLY.md', 'LICENSE', 'third_party/AllPlayTesla/LICENSE',
)
licenses = ('LICENSE', 'REVISION', 'THIRD_PARTY_NOTICES.md', 'THIRD_PARTY_NOTICES.zh-CN.md')


def package(profile, version):
    source = dist / profile
    files = {rel:source/rel for rel in payload}
    files['check_carplay_host.py'] = repo/'scripts/check_carplay_host.py'
    for name in licenses:
        rel = 'third_party/AllPlay/'+name
        files[rel] = repo / rel
    for rel, path in files.items():
        if path.is_symlink() or not path.is_file() or not path.resolve().is_relative_to(repo):
            raise ValueError(path)
        if rel.startswith('bin/') or rel.endswith('.so'):
            if not path.read_bytes().startswith(b'\x7fELF'):
                raise ValueError(path)
    ids = (source/'compatibility/qtcar.buildids').read_bytes()
    expected = repo/'cmake'/('' if profile=='default' else profile)
    if ids != (expected/'qtcar.buildids').read_bytes():
        raise ValueError('Wrong host profile')
    module = files['apps/AllPlayView/libAllPlayView.so'].read_bytes()
    if not all(line.split(b'=')[1] in module for line in ids.splitlines()):
        raise ValueError('Plugin does not match the target host')
    prefix = 'allplay-carplay-only-'+version
    target = dist / (prefix+'.tar.gz')
    tmp = target.with_suffix('.tmp')
    with archive(tmp,'w:gz') as out:
        for rel, path in sorted(files.items()):
            info = out.gettarinfo(str(path),prefix+'/'+rel)
            info.uid=info.gid=0
            info.uname=info.gname=''
            with path.open('rb') as stream:
                out.addfile(info,stream)
    with archive(tmp,'r:gz') as check:
        if len(check.getmembers()) != len(files):
            raise ValueError('Unexpected archive contents')
        for rel,path in files.items():
            member=check.getmember(prefix+'/'+rel)
            if not member.isfile() or check.extractfile(member).read()!=path.read_bytes():
                raise ValueError(rel)
    tmp.replace(target)
    digest = sha256(target.read_bytes()).hexdigest()
    target.with_suffix('.gz.sha256').write_text(digest+'  '+target.name+'\n',encoding='ascii')
    print(target.name,digest)


if __name__ == '__main__':
    package('default','2026.26.200.11')
    package('2026.2.11','2026.2.11')
