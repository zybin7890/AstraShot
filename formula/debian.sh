#!/usr/bin/env bash
# Build the optional offline equation recognizer on Debian 13.
set -euo pipefail
umask 022
src=$(cd -- "$(dirname -- "$0")" && pwd -P)
models=$(realpath -e -- "${1:?Pass the path to the four upstream model files}")
dest=${2:-"$src/../dist"}
name=astrashot-formula
arch=$(dpkg --print-architecture)
[[ $arch == amd64 ]]
version=$(sed -n 's/^project(AstraShot VERSION \([0-9.]*\) LANGUAGES.*/\1/p' "$src/../CMakeLists.txt")
dpkg --validate-version "$version"
mkdir -p -- "$dest"
dest=$(realpath -- "$dest")
stage=$(mktemp -d -t astrashot-formula.XXXXXXXXXX)
trap 'rm -rf -- "$stage"' EXIT
cd "$stage"
pkg=$stage/root
bin=$pkg/usr/lib/astrashot
doc=$pkg/usr/share/doc/$name
install -d "$bin/models" "$doc" "$pkg/DEBIAN" debian
install -m644 "$models"/{decoder.onnx,encoder.onnx,image_resizer.onnx,tokenizer.json} "$bin/models"
(cd "$bin/models" && sha256sum --strict --check "$src/SHA256SUMS")
install -m644 "$src"/{README.md,SHA256SUMS,RapidLaTeXOCR-LICENSE,LaTeX-OCR-LICENSE} "$doc"
cat "$src/../LICENSE" "$src"/{RapidLaTeXOCR-LICENSE,LaTeX-OCR-LICENSE} > "$doc/copyright"
nice -n 10 g++ -std=c++26 -O2 -DNDEBUG -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
  -Wl,-z,relro,-z,now -o "$bin/$name" "$src/main.cpp" $(pkg-config --cflags --libs Qt6Core Qt6Gui libonnxruntime)
strip --strip-unneeded "$bin/$name"
cat > debian/control <<'EOF'
Source: astrashot-formula
Section: graphics
Priority: optional
Maintainer: AstraShot contributors
Rules-Requires-Root: no

Package: astrashot-formula
Architecture: amd64
Depends: ${shlibs:Depends}
Description: Local formula recognition for AstraShot
 Convert a single equation image to editable LaTeX.
EOF
deps=$(dpkg-shlibdeps -O "$bin/$name" | sed -n 's/^shlibs:Depends=//p')
[[ -n $deps ]]
cat > "$pkg/DEBIAN/control" <<EOF
Package: $name
Version: $version
Section: graphics
Priority: optional
Architecture: $arch
Maintainer: AstraShot contributors
Installed-Size: $(du -sk "$pkg/usr" | cut -f1)
Depends: $deps
Enhances: astrashot
Description: Local formula recognition for AstraShot
 Convert a single screenshot of a typeset equation into editable LaTeX.
 Includes the RapidLaTeXOCR v0.0.0 model files for offline inference.
EOF
(cd "$pkg" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
deb="${name}_${version}_${arch}.deb"
dpkg-deb --build --root-owner-group --threads-max=2 -Zzstd -z4 "$pkg" "$stage/$deb"
install -m644 "$stage/$deb" "$dest/$deb"
(cd "$dest" && sha256sum "$deb" | tee "$deb.sha256")
