#!/bin/bash
# SPDX-License-Identifier: MIT
# make-apt-repo.sh - turn build/*.deb into a static APT repository under docs/.
#
#   tools/make-apt-repo.sh
#
# The layout is the one apt expects:
#   docs/pool/main/l/lyradesk/*.deb
#   docs/dists/stable/main/binary-amd64/Packages{,.gz}
#   docs/dists/stable/Release
#
# GitHub Pages serves docs/ as the site root, so the source line is:
#   deb [trusted=yes] https://<user>.github.io/lyradesk/ stable main
#
# [trusted=yes] is honest about what this is: a small project repo without
# a Debian archive key.  If you mirror it, sign Release with your own key
# and ship the public half with signed-by=.
set -e
cd "$(dirname "$0")/.."

OUT=docs
DIST=$OUT/dists/stable
POOL=$OUT/pool/main/l/lyradesk
ARCH=amd64

[ -n "$(ls build/lyradesk_*.deb 2>/dev/null)" ] || {
    echo "no .deb in build/ - run tools/build-deb.sh first" >&2
    exit 1
}

rm -rf "$OUT/dists" "$OUT/pool"
mkdir -p "$POOL" "$DIST/main/binary-$ARCH"
cp build/lyradesk_*.deb "$POOL/"

pkgs=""
for deb in "$POOL"/*.deb; do
    name=$(basename "$deb")
    size=$(stat -c%s "$deb")
    md5=$(md5sum "$deb" | cut -d' ' -f1)
    sha=$(sha256sum "$deb" | cut -d' ' -f1)
    {
        dpkg-deb -f "$deb"
        echo "Filename: pool/main/l/lyradesk/$name"
        echo "Size: $size"
        echo "MD5sum: $md5"
        echo "SHA256: $sha"
    } >> "$DIST/main/binary-$ARCH/Packages"
    echo >> "$DIST/main/binary-$ARCH/Packages"
    pkgs="$pkgs $name"
done

gzip -9nc "$DIST/main/binary-$ARCH/Packages" > "$DIST/main/binary-$ARCH/Packages.gz"

rel="$DIST/Release"
{
    echo "Origin: Lyra"
    echo "Label: LyraDesk"
    echo "Suite: stable"
    echo "Codename: stable"
    echo "Architectures: $ARCH"
    echo "Components: main"
    echo "Description: LyraDesk packages"
    echo "Date: $(date -Ru)"
    echo "MD5Sum:"
    for f in main/binary-$ARCH/Packages main/binary-$ARCH/Packages.gz; do
        printf ' %s %16s %s\n' "$(md5sum "$DIST/$f" | cut -d' ' -f1)" \
            "$(stat -c%s "$DIST/$f")" "$f"
    done
    echo "SHA256:"
    for f in main/binary-$ARCH/Packages main/binary-$ARCH/Packages.gz; do
        printf ' %s %16s %s\n' "$(sha256sum "$DIST/$f" | cut -d' ' -f1)" \
            "$(stat -c%s "$DIST/$f")" "$f"
    done
} > "$rel"

echo "apt    : $(ls "$POOL"/*.deb | wc -l) package(s), $pkgs"
echo "source : deb [trusted=yes] https://xiaowu152.github.io/lyradesk/ stable main"
