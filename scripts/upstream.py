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
import zlib

ROOT = "https://download.max.ru/linux/rpm/"
BASE = ROOT + "el/9/x86_64/"
KEY_SHA256 = "e9afa137e06c399a0ce41b61a016750da9214343b3f71a098d686fd6281b592a"
VERSION = re.compile(r"[0-9]+(?:\.[0-9]+){3}")
SHA256 = re.compile(r"[0-9a-f]{64}")
BAD_INDEX = "MAX-R11: malformed or incomplete repository metadata"
BAD_PACKAGE = "MAX-R03: invalid MAX RPM filename, version or SHA256"
BAD_SIGNATURE = "MAX-R05: missing or invalid RPM signature"


def fetch(url):
    with urllib.request.urlopen(url, timeout=90) as response:
        return response.read()


def trusted_key():
    key = fetch(ROOT + "public.asc")
    if hashlib.sha256(key).hexdigest() != KEY_SHA256:
        raise ValueError("MAX-R01: vendor key SHA256 mismatch")
    return key


def resolve():
    with tempfile.TemporaryDirectory() as folder:
        keyring = Path(folder) / "max.gpg"
        url = BASE + "repodata/repomd.xml"
        xml = fetch(url)
        signature = Path(folder) / "repomd.asc"
        signature.write_bytes(fetch(url + ".asc"))
        try:
            subprocess.run(["gpg", "--homedir", folder, "--batch", "--dearmor", "-o", keyring],
                           input=trusted_key(), check=True)
            subprocess.run(["gpgv", "--keyring", keyring, signature, "-"], input=xml, check=True)
        except subprocess.CalledProcessError as error:
            raise ValueError("MAX-R08: invalid repository signature or key") from error
    try:
        primary, = ET.fromstring(xml).findall("{*}data[@type='primary']")
        location, = primary.findall("{*}location")
        checksum, = primary.findall("{*}checksum[@type='sha256']")
        if not SHA256.fullmatch(checksum.text or ""):
            raise ValueError
    except (ValueError, ET.ParseError) as error:
        raise ValueError(BAD_INDEX) from error
    href = location.get("href", "")
    if not re.fullmatch(r"repodata/[A-Za-z0-9_-]*primary\.xml\.gz", href):
        raise ValueError("MAX-R02: invalid primary path")
    data = fetch(BASE + href)
    if hashlib.sha256(data).hexdigest() != checksum.text:
        raise ValueError("MAX-R06: package list SHA256 mismatch")
    try:
        xml = gzip.decompress(data)
    except (OSError, EOFError, zlib.error) as error:
        raise ValueError(BAD_INDEX) from error
    return select(xml)


def version_number(ver, rel, filename_version):
    # MAX uses RPM revision 1. Only the authenticated filename has the build number.
    if re.fullmatch(r"[0-9]+(?:\.[0-9]+){2}", ver):
        if rel == "1":
            if filename_version.startswith(ver + ".") and VERSION.fullmatch(filename_version):
                return filename_version
            return ver + ".0"
        ver += "." + rel.partition(".")[0]
    return ver if VERSION.fullmatch(ver) else None


def select(xml):
    try:
        packages = ET.fromstring(xml).findall("{*}package")
    except ET.ParseError as error:
        raise ValueError(BAD_INDEX) from error
    candidates = []
    for pkg in packages:
        if pkg.findtext("{*}name", "").lower() != "max":
            continue
        arch = pkg.findtext("{*}arch")
        if arch and arch != "x86_64":
            continue
        links = [node.get("href", "") for node in pkg.findall("{*}location")]
        filename = links[0].removeprefix("MAX-").removesuffix(".rpm") if len(links) == 1 else ""
        versions = pkg.findall("{*}version")
        version = None
        if len(versions) == 1:
            version = version_number(versions[0].get("ver", ""), versions[0].get("rel", ""), filename)
        if not arch or not version:
            raise ValueError("MAX-R12: invalid or missing MAX version or architecture")
        number = tuple(map(int, version.split(".")))
        for href in links:
            if href.startswith("MAX-") and href.endswith(".rpm") and VERSION.fullmatch(href[4:-4]):
                number = max(number, tuple(map(int, href[4:-4].split("."))))
        candidates.append((number, version, links, pkg))
    if not candidates:
        raise ValueError("MAX-R04: no MAX x86_64 RPM")
    newest = max(row[0] for row in candidates)
    matches = set()
    for number, version, links, pkg in candidates:
        if number != newest:
            continue
        sums = [node.text for node in pkg.findall("{*}checksum[@type='sha256']")]
        if (links != [f"MAX-{version}.rpm"] or len(sums) != 1
                or not SHA256.fullmatch(sums[0] or "")):
            raise ValueError(BAD_PACKAGE)
        matches.add((version, sums[0]))
    if len(matches) != 1:
        raise ValueError("MAX-R09: conflicting entries for the latest MAX RPM")
    return matches.pop()


def verify_rpm(version):
    with tempfile.TemporaryDirectory() as folder:
        keyfile = Path(folder) / "public.asc"
        keyfile.write_bytes(trusted_key())
        cmd = ["rpmkeys", "--dbpath", folder]
        try:
            subprocess.run(cmd + ["--import", keyfile], check=True)
            report = subprocess.check_output(cmd + ["--checksig", "--verbose", "max.rpm"],
                                             env=dict(os.environ, LC_ALL="C"), text=True)
        except subprocess.CalledProcessError as error:
            raise ValueError(BAD_SIGNATURE) from error
        if not re.search(r"Signature.*: OK", report, re.IGNORECASE):
            raise ValueError(BAD_SIGNATURE)
        try:
            header = subprocess.check_output([
                "rpm", "--dbpath", folder, "-qp", "--queryformat",
                "%{NAME}\t%{ARCH}\t%{VERSION}\t%{RELEASE}", "max.rpm"
            ], text=True)
            name, arch, ver, rel = header.split("\t")
            if name.lower() != "max" or arch != "x86_64" or version_number(ver, rel, version) != version:
                raise ValueError
        except (ValueError, subprocess.CalledProcessError) as error:
            raise ValueError("MAX-R10: unexpected MAX RPM header identity") from error


def download(version, digest):
    if not VERSION.fullmatch(version) or not SHA256.fullmatch(digest):
        raise ValueError(BAD_PACKAGE)
    subprocess.run(["aria2c", "--no-conf", "-x", "8", "-s", "8",
                    "--auto-file-renaming=false", "--allow-overwrite=false",
                    "-o", "max.rpm", BASE + f"MAX-{version}.rpm"], check=True)
    with open("max.rpm", "rb") as rpm:
        if hashlib.file_digest(rpm, "sha256").hexdigest() != digest:
            raise ValueError("MAX-R07: downloaded RPM SHA256 mismatch")
    verify_rpm(version)


if __name__ == "__main__":
    if len(sys.argv) == 1:
        version, digest = resolve()
        print(f"MAX {version} sha256={digest}")
        with open(os.environ["GITHUB_OUTPUT"], "a") as out:
            print(f"version={version}\nrpm_sha={digest}", file=out)
    else:
        download(*sys.argv[1:])
