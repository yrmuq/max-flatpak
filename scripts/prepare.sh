#!/bin/bash
set -euo pipefail
trap 'echo "MAX-P01: failed to stage the official client at line $LINENO" >&2' ERR
python3 scripts/upstream.py "$VERSION" "$RPM_SHA"
rm -rf payload stage
mkdir payload
(cd payload && rpm2cpio ../max.rpm | cpio -idm)
test -x payload/usr/share/max/bin/max
mkdir -p stage
mv payload/usr/share/max stage/max
test -f stage/max/plugins/platforms/libqxcb.so
test -f stage/max/bin/max-service/lib64/libpulsecommon-14.0.so
cp -a /usr/include/x86_64-linux-gnu/qt6 stage/qt-headers

ICON=$(find payload/usr/share/icons -type f -name '*.png' -printf '%s %p\n' | sort -nr | head -n 1 | cut -d' ' -f2- || true)
if [ -z "$ICON" ]; then
  ICON=payload/usr/share/pixmaps/max.png
fi
test -f "$ICON"
cp "$ICON" ru.max.Unofficial.png

sed -i "s|VERSION_PLACEHOLDER|$VERSION|g" ru.max.Unofficial.metainfo.xml
sed -i "s|DATE_PLACEHOLDER|$(date +%Y-%m-%d)|g" ru.max.Unofficial.metainfo.xml
