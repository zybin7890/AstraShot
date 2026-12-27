#!/usr/bin/env bash
# Offline, rootless Debian 13 packaging. See README.md for inputs and smoke tests.
set -euo pipefail
umask 022
export LC_ALL=C TZ=UTC
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1743096530}
[[ $SOURCE_DATE_EPOCH =~ ^[0-9]+$ ]] || { echo 'Invalid SOURCE_DATE_EPOCH' >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
check_only=no
if [[ ${1:-} == --check ]]; then check_only=yes; shift; fi
(( $# <= 2 )) || { echo "Usage: bash build.sh [--check] [translateLocally-dir] [output-dir]" >&2; exit 2; }
models=$(realpath -e -- "${1:-$here/../testpack/translateLocally}")
dest=${2:-$here/dist}
name=astrashot-lang-en-zh
version=2.0-1
deb="${name}_${version}_all.deb"
base=$(realpath -e -- "${TMPDIR:-/tmp}")
stage=$(mktemp -d "$base/$name.XXXXXXXX")
cleanup() {
    if [[ $stage == "$base/$name".???????? && -d $stage && -O $stage &&
          ! -L $stage && $(realpath -e -- "$stage") == "$stage" ]]; then
        rm -rf -- "$stage"
    fi
}
trap cleanup EXIT
root=$stage/pkg
data=usr/share/astrashot/languages/translateLocally
doc=usr/share/doc/$name
install -d -m 0755 "$root/DEBIAN" "$root/$doc"

# Only copy manifest entries. Never pick up caches, downloads, external executables
# or even alternate configuration files from the input translation directory.
install_set() {
    local src=$1 manifest=$2 expected=$3 hash rel count=0
    while read -r hash rel; do
        [[ $hash =~ ^[a-f0-9]{64}$ && $rel =~ ^astra-(enzh|zhen)-base/[a-z][a-z0-9._]+$ &&
           -f $src/$rel && ! -L $src/$rel && ! -e $root/$data/$rel ]] ||
            { echo "Missing or invalid file: $rel" >&2; exit 1; }
        install -D -m 0644 -- "$src/$rel" "$root/$data/$rel"
        ((++count))
    done < "$here/$manifest"
    [[ $count == "$expected" ]] || { echo "Unexpected count in $manifest" >&2; exit 1; }
}
install_set "$models" models.sha256 7
install_set "$here/profiles" profiles.sha256 4
for file in copyright LICENSE models.sha256 profiles.sha256 \
    third-party/MPL-2.0.txt third-party/translateLocally-LICENCE.md \
    provenance/models.tsv provenance/enzh.json provenance/zhen.json; do
    install -D -m 0644 -- "$here/$file" "$root/$doc/$file"
done
verify_data() {
    (cd -- "$1/$data"
     sha256sum --strict -c "$here/models.sha256" "$here/profiles.sha256"
     [[ $(find . -type f | wc -l) == 11 && -z $(find . -type l -print -quit) ]])
}
verify_data "$root"
size=$(cd -- "$root" && find usr -printf '%y %s\n' |
    awk '{n += ($1 == "f" ? int(($2+1023)/1024) : 1)} END {print n}')
cat > "$root/DEBIAN/control" <<EOF
Package: $name
Version: $version
Architecture: all
Section: localization
Priority: optional
Maintainer: AstraShot contributors
Installed-Size: $size
Suggests: translatelocally
Description: Offline English and Simplified Chinese translation models for AstraShot
 Mozilla Firefox Translations 2.0 base models for English to Simplified
 Chinese and the reverse direction, with translateLocally profiles.
 The translation engine is distributed separately.
EOF
(cd -- "$root" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
find "$root" -exec touch --date="@$SOURCE_DATE_EPOCH" -- {} +
if [[ $check_only == yes ]]; then
    echo "Staged and verified 7 Mozilla files and 4 profiles ($size KiB). No package built."
    exit 0
fi
dpkg-deb --root-owner-group --threads-max=1 -Zxz -z4 --build "$root" "$stage/$deb"
dpkg-deb --raw-extract "$stage/$deb" "$stage/verify"
(cd -- "$stage/verify" && md5sum --strict --quiet -c DEBIAN/md5sums)
verify_data "$stage/verify"
mkdir -p -- "$dest"
(cd -- "$stage" && sha256sum "$deb" > "$deb.sha256")
install -m 0644 -- "$stage/$deb" "$stage/$deb.sha256" "$dest/"
(cd -- "$dest" && sha256sum --strict -c "$deb.sha256" && cat "$deb.sha256")
