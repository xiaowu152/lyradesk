#!/bin/bash
# SPDX-License-Identifier: MIT
# build-deb.sh - assemble lyradesk_<version>_amd64.deb without debhelper.
#
#   tools/build-deb.sh
#
# The package is a single binary and an X session file; debhelper would
# add a build-dependency for no reason.  dpkg-deb does the work.
set -e
cd "$(dirname "$0")/.."

VERSION=$(sed -n '1s/.*(\(.*\)).*/\1/p' debian/changelog)
ARCH=amd64
ROOT=build/deb/lyradesk_${VERSION}_${ARCH}

[ -n "$VERSION" ] || { echo "no version in debian/changelog" >&2; exit 1; }

make -s

rm -rf "$ROOT"
install -Dm755 lyradesk "$ROOT/usr/bin/lyradesk"
install -Dm644 debian/lyradesk.desktop "$ROOT/usr/share/xsessions/lyradesk.desktop"
install -Dm644 LICENSE "$ROOT/usr/share/doc/lyradesk/copyright"
install -Dm644 LICENSE "$ROOT/usr/share/doc/lyradesk/LICENSE"
install -Dm644 LICENSES/OFL-1.1.txt "$ROOT/usr/share/doc/lyradesk/OFL-1.1.txt" 2>/dev/null || true
cp debian/changelog "$ROOT/usr/share/doc/lyradesk/changelog"
gzip -9n "$ROOT/usr/share/doc/lyradesk/changelog"

mkdir -p "$ROOT/DEBIAN"
sed -e "s/@VERSION@/$VERSION/" \
    -e "s/@ARCH@/$ARCH/" \
    -e "s/@SIZE@/$(du -sk "$ROOT/usr" | cut -f1)/" \
    debian/control.in > "$ROOT/DEBIAN/control"

dpkg-deb --build --root-owner-group "$ROOT" "build/lyradesk_${VERSION}_${ARCH}.deb"
dpkg-deb -I "build/lyradesk_${VERSION}_${ARCH}.deb" | sed -n '1,20p'
