#!/bin/bash
set -euo pipefail
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
trap 'echo "MAX-V01: wrapper validation failed at line $LINENO" >&2' ERR
python3 - <<'PY'
from pathlib import Path
import xml.etree.ElementTree as ET
import yaml
for path in [*Path(".github").rglob("*.yml"), *Path(".").glob("*.yaml")]:
    yaml.safe_load(path.read_text())
ET.parse("ru.max.Unofficial.metainfo.xml")
for path in Path("scripts").glob("*.py"):
    compile(path.read_text(), str(path), "exec")
PY
sh -n run_max.sh
for script in scripts/*.sh tests/*.sh; do bash -n "$script"; done
test -s assets/logo.webp
gcc -shared -fPIC -O2 -Wall -Wextra -Werror -o "$work/stub.so" netlink_stub.c -ldl
gcc -Wall -Wextra -Werror tests/locks.c -o "$work/locks" -pthread
LD_PRELOAD="$work/stub.so" "$work/locks"
python3 - <<'PY'
from pathlib import Path
import re
import yaml
project = yaml.safe_load(Path(".github/project.yml").read_text())
build = yaml.safe_load(Path(".github/workflows/build.yml").read_text())
assert set(project["inputs"]) == set(build[True]["push"]["paths"]), "MAX-V02: release filters differ"
codes = set()
for path in [*Path("scripts").glob("*.*"), *Path("tests").glob("*.sh"), Path("run_max.sh"), Path("netlink_stub.c"), Path("audio.cpp")]:
    codes.update(re.findall(r"MAX-[A-Z][0-9]{2}", path.read_text()))
documented = re.findall(r"^\| (MAX-[A-Z][0-9]{2}) ", Path("docs/errors.md").read_text(), re.M)
assert len(documented) == len(set(documented)) and codes <= set(documented), "MAX-V03: check diagnostic codes"
PY
