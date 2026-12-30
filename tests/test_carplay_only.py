"""Check what is actually linked, including optimized Release builds."""
from configparser import ConfigParser
from pathlib import Path
import re
import struct
import subprocess
import sys

profile, plugin, backend, *workers = map(Path,sys.argv[1:])

# Registration is supplied by the host. Keep the original manifest, plugin
# entry point and recovery of a missing icon for an already registered view.
app = plugin.parent
manifest = ConfigParser(interpolation=None)
manifest.read(app / 'app.conf', encoding='utf-8')
general = manifest['General']
assert general['name'] == '"AllPlay"'
assert general['class'] == '"AllPlayView"' and app.name == 'AllPlayView'
assert general['standardwindow'] == '"true"' and plugin.name == 'libAllPlayView.so'
assert general['icon'] == '"allplay.png"'
icon = (app / 'allplay.png').read_bytes()
assert icon[:8] == b'\x89PNG\r\n\x1a\n' and icon[12:16] == b'IHDR'
assert struct.unpack_from('>II', icon, 16) == (180, 180)

for path in (plugin,backend,*workers):
    data=path.read_bytes()
    assert data.startswith(b'\x7fELF'), path
    for word in (b'rootssh-admin', b'/usr/local/bin/sdv', b'ptrace_call', b'allplay_sched4',
                 b'apparmor_parser', b'/sys/kernel/security/xpin', b'va-block',
                 b'_ALLPLAY_GEOFENCE_', b'_ALLPLAY_OTA_', b'GUI_suppressSoftwareUpdatePopup',
                 b'checkSentinelFileName', b'shouldRequestCurrentServiceFirmare',
                 b'PROC_ICE_X_REBOOT', b'sv restart', b'/wifi.resume', b'BEGIN PRIVATE KEY'):
        assert word not in data,(path,word)
for line in profile.read_text().splitlines():
    key, value = line.split('=')
    assert len(value)==40 and value.encode() in plugin.read_bytes(),key
symbols=subprocess.check_output(['nm','-DC',plugin],text=True)
assert re.search(r'^[0-9a-fA-F]+\s+T\s+LoadPlugin$', symbols, re.M)
imports = [line for line in symbols.splitlines() if line.lstrip().startswith('U ')]
for method in ('::appByName(', '::getAppWindow(', 'AppLauncher::getLauncherInfo(',
               'AppLauncherInfo::makeApp(', 'CenterDisplay::addLauncherToBars(',
               'AppLauncher::setLauncherAvailable(', 'AppLauncher::updateVisibleIcons('):
    assert any(method in line for line in imports), method
# 2026.2.11 uses the manifest and does not export the icon setter.
has_icon_setter = any('AppLauncherInfo::setIconFilepath(' in line for line in imports)
assert has_icon_setter == (profile.parent.name != '2026.2.11'), profile
for symbol in ('::setValue(bool const&)', ' mprotect', ' ptrace', ' mount@', ' umount',
               'GUI_muteAudioRequest', 'GUI_navAudioVolume'):
    assert symbol not in symbols, symbol
help_text=subprocess.check_output([backend,'--help'],stderr=subprocess.STDOUT)
assert b'--service' in help_text
assert b'bluetooth' in help_text and b'hotspot' in help_text and b'va-block' not in help_text
