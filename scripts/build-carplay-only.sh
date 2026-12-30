#!/usr/bin/env bash
# Isolated build of the CarPlay plugin and its own runtime. No vehicle access.
set -euo pipefail
cd "$(dirname "$0")/.."
docker_bin=${DOCKER_BIN:-docker}
if ! command -v "$docker_bin" >/dev/null && [[ -x /Applications/Docker.app/Contents/Resources/bin/docker ]]; then
    docker_bin=/Applications/Docker.app/Contents/Resources/bin/docker
fi
qt=${QT4_INCLUDE:-build/deps/usr/include/qt4}
[[ -f "$qt/QtCore/QObject" ]] || { echo 'Missing Qt 4.8.7 headers. Set QT4_INCLUDE.' >&2; exit 1; }
qt=$(cd "$qt" && pwd -P)
work="$PWD/build/carplay-only"
mkdir -p "$work" "$PWD/dist/carplay-only"
python3 -B tests/test_carplay_check.py
# Containers on Docker Desktop have no passwd entry for the host UID.
# Provide a temporary, non-login identity to the isolated test bus only.
uid=$(id -u)
gid=$(id -g)
[[ $uid != 0 ]] || { echo 'Run the build as a regular user.' >&2; exit 1; }
printf 'root:x:0:0:root:/root:/bin/false\ncarplay:x:%s:%s:Test:/tmp:/bin/false\n' "$uid" "$gid" > "$work/test-users"
inputs=()
for item in CMakeLists.txt CARPLAY_ONLY.md LICENSE assets cmake core host platform src tests third_party/AllPlay third_party/AllPlayTesla tools; do
    inputs+=(-v "$PWD/$item:/src/$item:ro")
done
"$docker_bin" run --rm --pull=never --network none --platform linux/amd64 \
    --user "$uid:$gid" -v "$work/test-users:/etc/passwd:ro" -e HOME=/tmp --cap-drop ALL --security-opt=no-new-privileges \
    "${inputs[@]}" -v "$qt:/headers:ro" -v "$work:/build" -v "$PWD/dist/carplay-only:/dist" \
    "${BUILD_IMAGE:-local/allplay-tesla:native}" sh -ec '
        for profile in default 2026.2.11; do
            dir=/build/$profile
            cmake -S /src -B "$dir" -DALLPLAY_CARPLAY_ONLY=ON -DALLPLAY_QTCAR_PROFILE="$profile" \
                -DALLPLAY_BUILD_PLUGIN=ON -DQT4_INCLUDE=/headers -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
            cmake --build "$dir" -j 8
            ctest --test-dir "$dir" --output-on-failure --timeout 90 -j 3
            cmake --install "$dir" --prefix "/dist/$profile" --strip
        done
    '
python3 -B scripts/package_carplay_only.py
