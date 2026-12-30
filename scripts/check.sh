#!/bin/bash
set -euo pipefail
trap 'echo "MAX-V01: wrapper validation failed at line $LINENO" >&2' ERR
python3 -B - <<'PY'
from collections import Counter
from pathlib import Path
import re
import xml.etree.ElementTree as ET
import yaml

project = yaml.safe_load(Path(".github/project.yml").read_text())
build = yaml.safe_load(Path(".github/workflows/build.yml").read_text())
for file in [".github/workflows/trivy.yml", ".github/workflows/update-libs.yml",
             project["desktop"]["libraries"], project["desktop"]["manifest"]]:
    yaml.safe_load(Path(file).read_text())
ET.parse("ru.max.Unofficial.metainfo.xml")
assert set(project["inputs"]) == set(build[True]["push"]["paths"]), "MAX-V02: release filters differ"

sources = [
    "scripts/upstream.py", "scripts/bump-libs.py", "scripts/prepare.sh", "scripts/check.sh",
    "scripts/verify-main.sh", "run_max.sh", "netlink_stub.c", "audio.cpp",
    "tests/audio-session.sh", "tests/audio-signal.py", "tests/launch.sh",
    "tests/installed.sh", "tests/check.sh", "tests/pack-libs.c",
]
codes = Counter()
for name in sources:
    path = Path(name)
    data = path.read_text()
    if path.suffix == ".py":
        compile(data, name, "exec")
    codes.update(re.findall(r"MAX-[A-Z][0-9]{2}", data))
catalog = Counter(re.findall(r"^\| (MAX-[A-Z][0-9]{2}) ", Path("docs/errors.md").read_text(), re.M))
assert catalog == codes and all(n == 1 for n in codes.values()), (
    "MAX-V03: check diagnostic codes", codes - catalog, catalog - codes)
PY
sh -n run_max.sh
for script in scripts/{prepare,check,verify-main}.sh tests/{audio-session,check,installed,launch,locks-extra}.sh; do
    bash -n "$script"
done
test -s assets/logo.webp
python3 -B tests/packaging.py
bash tests/check.sh
