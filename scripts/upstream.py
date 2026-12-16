"""Resolve a MAX build through signed repomd, primary metadata and RPM."""
import gzip
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET

ROOT = "https://download.max.ru/linux/rpm/"
BASE = ROOT + "el/9/x86_64/"
KEY_SHA256 = "e9afa137e06c399a0ce41b61a016750da9214343b3f71a098d686fd6281b592a"
PACKAGE = re.compile(r"MAX-([0-9]+(?:\.[0-9]+){3})\.rpm")


def fetch(url):
    with urllib.request.urlopen(url, timeout=90) as response:
        return response.read()


def check(data, expected):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError("MAX-R01: SHA256 mismatch")


def resolve():
    with tempfile.TemporaryDirectory() as folder:
        key = fetch(ROOT + "public.asc")
        check(key, KEY_SHA256)
        keyring = Path(folder) / "max.gpg"
        subprocess.run(["gpg", "--homedir", folder, "--batch", "--dearmor", "-o", keyring],
                       input=key, check=True)
        url = BASE + "repodata/repomd.xml"
        xml = fetch(url)
        signature = Path(folder) / "repomd.asc"
        signature.write_bytes(fetch(url + ".asc"))
        subprocess.run(["gpgv", "--keyring", keyring, signature, "-"], input=xml, check=True)
    primary = ET.fromstring(xml).find("{*}data[@type='primary']")
    href = primary.find("{*}location").attrib["href"]
    if not re.fullmatch(r"repodata/[A-Za-z0-9_-]*primary\.xml\.gz", href):
        raise ValueError("MAX-R02: invalid primary path")
    data = fetch(BASE + href)
    check(data, primary.find("{*}checksum[@type='sha256']").text)
    return select(gzip.decompress(data))


def select(xml):
    packages = []
    for pkg in ET.fromstring(xml).findall("{*}package"):
        if pkg.findtext("{*}name", "").lower() != "max" or pkg.findtext("{*}arch") != "x86_64":
            continue
        match = PACKAGE.fullmatch(pkg.find("{*}location").attrib["href"])
        digest = pkg.find("{*}checksum[@type='sha256']").text
        if not match or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ValueError("MAX-R03: invalid MAX RPM metadata")
        version = match[1]
        packages.append((tuple(map(int, version.split("."))), version, digest))
    if not packages:
        raise ValueError("MAX-R04: no MAX x86_64 RPM")
    _, version, digest = max(packages)
    return version, digest


def download(version, digest):
    name = f"MAX-{version}.rpm"
    if not PACKAGE.fullmatch(name):
        raise ValueError("MAX-R03: invalid MAX RPM metadata")
    subprocess.run(["aria2c", "-x", "8", "-s", "8", "--auto-file-renaming=false",
                    "--allow-overwrite=true", "-o", "max.rpm", BASE + name], check=True)
    with open("max.rpm", "rb") as rpm:
        if hashlib.file_digest(rpm, "sha256").hexdigest() != digest:
            raise ValueError("MAX-R01: SHA256 mismatch")
    with tempfile.TemporaryDirectory() as folder:
        key = fetch(ROOT + "public.asc")
        check(key, KEY_SHA256)
        keyfile = Path(folder) / "public.asc"
        keyfile.write_bytes(key)
        cmd = ["rpmkeys", "--dbpath", folder]
        subprocess.run(cmd + ["--import", keyfile], check=True)
        report = subprocess.check_output(cmd + ["--checksig", "--verbose", "max.rpm"],
                                         env=dict(os.environ, LC_ALL="C"), text=True)
        print(report)
        if not re.search(r"Signature.*: OK", report, re.IGNORECASE):
            raise ValueError("MAX-R05: missing RPM signature")


if __name__ == "__main__":
    if len(sys.argv) == 1:
        version, digest = resolve()
        print(f"MAX {version} sha256={digest}")
        with open(os.environ["GITHUB_OUTPUT"], "a") as out:
            print(f"version={version}\nrpm_sha={digest}", file=out)
    else:
        download(*sys.argv[1:])
