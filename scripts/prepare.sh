#!/bin/bash
set -euo pipefail
trap 'echo "MAX-P01: failed to stage the official client at line $LINENO" >&2' ERR
if [[ -e stage || -L stage ]]; then
  echo 'MAX-P02: refusing to replace the existing stage path' >&2
  exit 1
fi

work=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/max-rpm.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
source_root=$PWD
(
  cd "$work"
  python3 "$source_root/scripts/upstream.py" "$VERSION" "$RPM_SHA"
  mkdir payload
  cd payload
  rpm2cpio ../max.rpm | cpio --no-absolute-filenames -idmf '*.[eE][nN][vV]*'
)
test -x "$work/payload/usr/share/max/bin/max"
mkdir "$work/stage"
mv "$work/payload/usr/share/max" "$work/stage/max"
test -f "$work/stage/max/plugins/platforms/libqxcb.so"
test -f "$work/stage/max/bin/max-service/lib64/libpulsecommon-14.0.so"
mkdir "$work/stage/qt-headers"
tar --exclude='*.[eE][nN][vV]*' -C /usr/include/x86_64-linux-gnu/qt6 -cf - . |
  tar -C "$work/stage/qt-headers" -xf -

python3 - "$work" "$VERSION" <<'PY'
import datetime
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET
import zlib

root = Path(sys.argv[1])
share = root / "payload/usr/share"
out = root / "stage"
version = sys.argv[2]
icons = []
for pattern in ("icons/*/*/apps/*.png", "pixmaps/*.png"):
    for path in share.glob(pattern):
        if path.stem.lower() != "max" or path.is_symlink() or not path.is_file():
            continue
        data = path.read_bytes()
        if (len(data) < 33 or not data.startswith(b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR")
                or zlib.crc32(data[12:29]) != int.from_bytes(data[29:33], "big")
                or not data.endswith(b"\0\0\0\0IEND\xaeB`\x82")):
            continue
        width, height = struct.unpack(">II", data[16:24])
        if width == height and 0 < width <= 4096:
            icons.append((width, path))
if not icons:
    raise SystemExit("MAX-P03: no valid square MAX icon")
(out / "ru.max.Unofficial.png").write_bytes(max(icons)[1].read_bytes())

template = Path("ru.max.Unofficial.metainfo.xml")
info = ET.parse(template)
releases = info.findall("./releases/release")
if (len(releases) != 1 or releases[0].get("version") != "VERSION_PLACEHOLDER"
        or releases[0].get("date") != "DATE_PLACEHOLDER"):
    raise SystemExit("MAX-P04: unexpected metainfo release template")
releases[0].set("version", version)
releases[0].set("date", datetime.datetime.now(datetime.UTC).date().isoformat())
info.write(out / template.name, encoding="utf-8", xml_declaration=True)
PY

mv -nT "$work/stage" stage
test ! -e "$work/stage"
