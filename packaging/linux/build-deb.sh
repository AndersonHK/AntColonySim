#!/usr/bin/env bash
set -euo pipefail

source /etc/os-release
arch=$(dpkg --print-architecture)
if [[ "$ID" != ubuntu || "$VERSION_ID" != 24.04 || "$arch" != amd64 ]]; then
    echo 'Build this package on Ubuntu 24.04 LTS (amd64).' >&2
    exit 1
fi

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
output=${1:-"$repo/dist"}
mkdir -p -- "$output"
output=$(cd -- "$output" && pwd)
version=$(tr -d '[:space:]' < "$repo/VERSION")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

sdl_version=3.4.22
sdl_sha256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
sdl_archive=SDL3-$sdl_version.tar.gz
curl --fail --location --retry 3 --silent --show-error --output "$work/$sdl_archive" \
    "https://github.com/libsdl-org/SDL/releases/download/release-$sdl_version/$sdl_archive"
(cd -- "$work" && printf '%s  %s\n' "$sdl_sha256" "$sdl_archive" | sha256sum -c)
tar -xzf "$work/$sdl_archive" -C "$work"

cmake -S "$work/SDL3-$sdl_version" -B "$work/sdl-build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$work/sdl" \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF \
    -DSDL_EXAMPLES=OFF -DSDL_INSTALL_CPACK=OFF \
    -DSDL_X11=ON -DSDL_X11_XTEST=OFF -DSDL_WAYLAND=ON -DSDL_VULKAN=ON -DSDL_ALSA=ON \
    -DSDL_PULSEAUDIO=ON -DSDL_DBUS=ON
for backend in SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_WAYLAND SDL_VIDEO_VULKAN \
    SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_PULSEAUDIO HAVE_DBUS_DBUS_H; do
    if ! grep -Fxq "#define $backend 1" \
        "$work/sdl-build/include-config-release/build_config/SDL_build_config.h"; then
        echo "Required SDL backend unavailable: $backend" >&2
        exit 1
    fi
done
cmake --build "$work/sdl-build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
cmake --install "$work/sdl-build"

cmake -S "$repo" -B "$work/game-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_PREFIX_PATH="$work/sdl${CMAKE_PREFIX_PATH:+;$CMAKE_PREFIX_PATH}" \
    -DANTCOLONYSIM_TEST_DATA="${ANTCOLONYSIM_TEST_DATA:-}"
cmake --build "$work/game-build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
ctest --test-dir "$work/game-build" --output-on-failure

package="$work/package"
DESTDIR="$package" cmake --install "$work/game-build" --strip
docs="$package/usr/share/doc/antcolonysim"
mkdir -p "$docs"
{
    cat "$repo/LICENSE"
    printf '\nSDL %s (https://github.com/libsdl-org/SDL):\n\n' "$sdl_version"
    cat "$work/SDL3-$sdl_version/LICENSE.txt"
    printf '\nSDL yuv2rgb codec:\n\n'
    cat "$work/SDL3-$sdl_version/src/video/yuv2rgb/LICENSE"
    printf '\nSDL HIDAPI (BSD license option):\n\n'
    cat "$work/SDL3-$sdl_version/src/hidapi/LICENSE-bsd.txt"
    for protocol in "$work/SDL3-$sdl_version"/wayland-protocols/*.xml; do
        printf '\nSDL Wayland protocol %s:\n' "${protocol##*/}"
        sed -n '/<copyright>/,/<\/copyright>/p' "$protocol" | sed '1d;$d'
    done
} > "$docs/copyright"
install -Dm644 "$repo/NOTICE.md" "$docs/NOTICE.md"
install -Dm644 "$repo/packaging/linux/README.md" "$docs/README.md"
install -Dm644 "$repo/packaging/linux/org.antcolonysim.engine.desktop" \
    "$package/usr/share/applications/org.antcolonysim.engine.desktop"
python3 "$repo/tools/build_icon.py" --output "$work/icon"
install -Dm644 "$work/icon/antcolonysim.png" \
    "$package/usr/share/icons/hicolor/256x256/apps/org.antcolonysim.engine.png"

mkdir -p "$work/debian" "$package/DEBIAN"
printf 'Source: antcolonysim\n\nPackage: antcolonysim\nArchitecture: amd64\n' > "$work/debian/control"
dependencies=$(cd -- "$work" && env -u LD_LIBRARY_PATH dpkg-shlibdeps -O \
    -e"$package/usr/bin/antcolonysim" -e"$package/usr/bin/antcolonysim-import")
dependencies=${dependencies#shlibs:Depends=}
cat > "$package/DEBIAN/control" <<CONTROL
Package: antcolonysim
Version: $version
Architecture: $arch
Section: games
Priority: optional
Installed-Size: $(du -sk "$package/usr" | cut -f1)
Maintainer: Anderson Klein <AndersonHK@users.noreply.github.com>
Homepage: https://github.com/AndersonHK/AntColonySim
Depends: $dependencies, libvulkan1, libasound2t64, libx11-6, libxext6, libwayland-client0, libwayland-cursor0, libwayland-egl1, libxkbcommon0
Recommends: libpulse0, libxrandr2, libxcursor1, libxi6, libxfixes3, libxss1, libdecor-0-0, xdg-desktop-portal | zenity
Description: Native ant colony simulation engine for DOS SimAnt data
 An unofficial native remake for the English DOS VGA edition of SimAnt.
 Includes the game engine and an importer that prepares the user's original
 installation for local play.
CONTROL
(
    cd -- "$package"
    find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums
)
artifact="antcolonysim_${version}_${arch}.deb"
dpkg-deb --root-owner-group --build "$package" "$work/$artifact"
install -m644 "$work/$artifact" "$output/$artifact"
sha256sum "$output/$artifact"
