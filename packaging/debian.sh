#!/usr/bin/env bash
# Run bash packaging/debian.sh [output-dir] on Debian 13 amd64.
set -euo pipefail
umask 022
src=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
dest=${1:-"$src/dist"}
name=astrashot
arch=$(dpkg --print-architecture)
[[ $arch == amd64 ]] || { echo "AstraShot targets amd64." >&2; exit 1; }
for tool in cmake ninja ctest dpkg-shlibdeps dpkg-deb desktop-file-validate strip; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 1; }
done
mkdir -p -- "$dest"
dest=$(realpath -- "$dest")
base=$(realpath -e -- "${TMPDIR:-/tmp}")
stage=$(mktemp -d "$base/astrashot-package-XXXXXXXX")
cleanup() {
    if [[ $stage == "$base"/astrashot-package-???????? && -d $stage && -O $stage &&
          ! -L $stage && $(realpath -e -- "$stage") == "$stage" ]]; then
        rm -rf -- "$stage"
    fi
}
trap cleanup EXIT
export HOME="$stage/home" TMPDIR="$stage/tmp" XDG_RUNTIME_DIR="$stage/runtime"
export XDG_CACHE_HOME="$stage/cache" XDG_CONFIG_HOME="$stage/config" XDG_DATA_HOME="$stage/data"
export LC_ALL=C.UTF-8 QT_QPA_PLATFORM=offscreen
mkdir -m 700 -- "$HOME" "$TMPDIR" "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(stat -c %Y "$src/CMakeLists.txt")}
build=${BUILD_DIR:-"$stage/build"}
mkdir -p -- "$build"
build=$(realpath -- "$build")
cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=ON -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG"
nice -n 10 cmake --build "$build" --parallel "${JOBS:-2}"
ctest --test-dir "$build" --no-tests=error --output-on-failure
cd "$stage"
pkg="$stage/root"
exe="$pkg/usr/bin/$name"
doc="$pkg/usr/share/doc/$name"
DESTDIR="$pkg" cmake --install "$build" --strip
desktop-file-validate "$pkg/usr/share/applications/$name.desktop"
install -d "$pkg/DEBIAN" debian
install -m644 "$src/LICENSE" "$doc/copyright"
gzip -9n "$doc/README.md"
cat > debian/control <<'EOF'
Source: astrashot
Section: graphics
Priority: optional
Maintainer: AstraShot contributors
Rules-Requires-Root: no

Package: astrashot
Architecture: amd64
Depends: ${shlibs:Depends}, qt6-qpa-plugins, qt6-wayland, xdg-desktop-portal, xdg-desktop-portal-kde, ffmpeg, gstreamer1.0-pipewire, gstreamer1.0-plugins-base
Description: Capture and annotate screenshots on KDE Plasma
 Select, annotate, pin, stitch, and export screenshots.
EOF
deps=$(dpkg-shlibdeps -O "$exe" | sed -n 's/^shlibs:Depends=//p')
[[ -n $deps ]]
version=$("$exe" --version)
[[ $version == 'AstraShot '* ]]
version=${version#AstraShot }
dpkg --validate-version "$version"
size=$(du -sk "$pkg/usr" | cut -f1)
cat > "$pkg/DEBIAN/control" <<EOF
Package: $name
Version: $version
Section: graphics
Priority: optional
Architecture: $arch
Maintainer: AstraShot contributors
Installed-Size: $size
Depends: $deps, qt6-qpa-plugins, qt6-wayland, xdg-desktop-portal, xdg-desktop-portal-kde, dbus-session-bus, ffmpeg, gstreamer1.0-pipewire, gstreamer1.0-plugins-base
Recommends: tesseract-ocr, tesseract-ocr-chi-sim, tesseract-ocr-eng, fonts-noto-cjk, qt6-image-formats-plugins
Suggests: pipewire-pulse | pulseaudio, translatelocally, astrashot-lang-en-zh, astrashot-formula
Description: Capture and annotate screenshots on KDE Plasma
 Capture via the Wayland desktop portal or X11, annotate and pin images,
 stitch scrolling content, recognize text and tables offline, export
 DOCX and XLSX, and record GIF, WebP or MP4 with optional MP4 audio.
EOF
(cd "$pkg" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
deb="${name}_${version}_${arch}.deb"
dpkg-deb --build --root-owner-group --threads-max=1 -Zxz -z6 "$pkg" "$stage/$deb"
dpkg-deb --raw-extract "$stage/$deb" "$stage/test-root"
(cd "$stage/test-root" && md5sum --check DEBIAN/md5sums)
[[ $("$stage/test-root/usr/bin/$name" --version) == "AstraShot $version" ]]
install -m644 "$stage/$deb" "$dest/$deb"
(cd "$dest" && sha256sum "$deb" | tee "$deb.sha256")
