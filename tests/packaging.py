"""Offline regression tests for package selection, staging, updates and promotion."""
from contextlib import chdir
import gzip
import hashlib
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
import zlib

import yaml


ROOT = Path(__file__).resolve().parents[1]


def script(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


vendor = script("upstream")
libs = script("bump-libs")
VERSION = "26.46.0.87845"
SHA = "a" * 64


def package(version=VERSION, href=None, digest=SHA):
    return f"""<package>
      <name>max</name><arch>x86_64</arch><version ver="{version}" rel="1"/>
      <checksum type="sha256">{digest}</checksum>
      <location href="{href or 'MAX-' + version + '.rpm'}"/>
    </package>"""


def select(*entries):
    return vendor.select('<metadata xmlns="http://linux.duke.edu/metadata/common">'
                         + "".join(entries) + "</metadata>")


class VendorTests(unittest.TestCase):
    def test_select_latest_by_metadata(self):
        older = package("26.9.9.99999", "old/location.rpm")
        self.assertEqual(select(older, package(), package()), (VERSION, SHA))
        split = package().replace(f'ver="{VERSION}" rel="1"', 'ver="26.46.0" rel="87845.el9"')
        self.assertEqual(select(split), (VERSION, SHA))

    def test_vendor_revision_is_not_the_build_number(self):
        normal = package().replace(f'ver="{VERSION}"', 'ver="26.46.0"')
        previous = normal.replace("87845", "87000")
        self.assertEqual(select(previous, normal), (VERSION, SHA))
        with self.assertRaisesRegex(ValueError, "MAX-R03"):
            select(normal.replace('ver="26.46.0"', 'ver="26.45.0"'))
        with patch.object(vendor, "trusted_key", return_value=b"dummy"), \
             patch.object(subprocess, "run"), \
             patch.object(subprocess, "check_output", side_effect=["Signature: OK", "max\tx86_64\t26.46.0\t1"]):
            vendor.verify_rpm(VERSION)

    def test_invalid_newest_cannot_fall_back(self):
        for bad in [package(digest=""), package(href="MAX-26.46.0.87844.rpm"),
                    package().replace("location", "other"), package().replace("checksum", "other")]:
            with self.assertRaisesRegex(ValueError, "MAX-R03"):
                select(package("26.45.0.88888"), bad)
        with self.assertRaisesRegex(ValueError, "MAX-R09"):
            select(package(), package(digest="b" * 64))
        with self.assertRaisesRegex(ValueError, "MAX-R03"):
            select(package(), package("26.45.0.88888", "MAX-26.47.0.90000.rpm"))
        with self.assertRaisesRegex(ValueError, "MAX-R12"):
            select(package().replace("<version", "<old"))

    def test_incomplete_index_and_bad_checksum(self):
        examples = [
            ("MAX-R11", b"<repomd/>"),
            ("MAX-R06", f"""<repomd><data type="primary">
                <checksum type="sha256">{SHA}</checksum>
                <location href="repodata/primary.xml.gz"/>
                </data></repomd>""".encode()),
        ]
        for code, data in examples:
            with patch.object(vendor, "trusted_key", return_value=b"dummy"), \
                 patch.object(vendor, "fetch", side_effect=[data, b"", b"bad"]), \
                 patch.object(subprocess, "run"), self.assertRaisesRegex(ValueError, code):
                vendor.resolve()

    def test_digest_errors_identify_the_affected_stage(self):
        with patch.object(vendor, "fetch", return_value=b"wrong key"), \
             self.assertRaisesRegex(ValueError, "MAX-R01"):
            vendor.trusted_key()
        with tempfile.TemporaryDirectory() as work, chdir(work), \
             patch.object(subprocess, "run"), self.assertRaisesRegex(ValueError, "MAX-R07"):
            Path("max.rpm").write_bytes(b"wrong package")
            vendor.download(VERSION, SHA)

    def test_signed_rpm_header_check(self):
        for header in ["other\tx86_64\t26.46.0\t87845", "max\ti686\t26.46.0\t87845",
                       "max\tx86_64\t26.46.0\t87846"]:
            with patch.object(vendor, "trusted_key", return_value=b"dummy"), \
                 patch.object(subprocess, "run"), \
                 patch.object(subprocess, "check_output", side_effect=["Signature: OK", header]), \
                 self.assertRaisesRegex(ValueError, "MAX-R10"):
                vendor.verify_rpm(VERSION)

    def test_signature_failure_keeps_code(self):
        with patch.object(vendor, "trusted_key", return_value=b"dummy"), \
             patch.object(subprocess, "run"), \
             patch.object(subprocess, "check_output", side_effect=subprocess.CalledProcessError(1, "rpmkeys")), \
             self.assertRaisesRegex(ValueError, "MAX-R05"):
            vendor.verify_rpm(VERSION)


class LibraryTests(unittest.TestCase):
    def test_check_pagination_and_series(self):
        with patch.object(libs, "fetch", side_effect=[
                (b'[{"name":"libXmu-1.4.0"}]', {"X-Next-Page": "2"}),
                (b'[{"name":"libXmu-1.3.2"}]', {})]):
            self.assertEqual(libs.latest_tag("test", "libXmu-", (1, 3, 1))["name"], "libXmu-1.3.2")
        for data in [b"{}", b"[]", b"not-json", b"[{}]"]:
            with patch.object(libs, "fetch", return_value=(data, {})), \
                 self.assertRaisesRegex(ValueError, "MAX-K04"):
                libs.latest_tag("test", "libXmu-", (1, 3, 1))

    def test_check_all_sources_even_reordered(self):
        data = yaml.safe_load((ROOT / "max-deps.yaml").read_text())
        with tempfile.TemporaryDirectory() as work:
            target = Path(work) / "max-deps.yaml"
            text = yaml.safe_dump(data, sort_keys=True).replace("sha256:", "# checksum\n    sha256:")
            target.write_text(text)
            with patch.object(libs, "latest_tag", return_value=None) as gitlab, \
                 patch.object(libs, "fetch_krb5", return_value=["1.22.1"]) as mit:
                libs.update(target)
            self.assertEqual(gitlab.call_count, 5)
            mit.assert_called_once()
            self.assertEqual(target.read_text(), text)
            data["modules"].pop(0)
            target.write_text(yaml.safe_dump(data))
            with self.assertRaisesRegex(ValueError, "MAX-K03"):
                libs.update(target)

    def test_preserve_format_and_update_all_mirrors(self):
        text = (ROOT / "max-deps.yaml").read_text()
        version = "1.22.99999"
        archive = gzip.compress(b"dummy")
        source = yaml.safe_load(text)["modules"][0]["sources"][0]
        with tempfile.TemporaryDirectory() as work:
            target = Path(work) / "max-deps.yaml"
            target.write_text(text + "# keep this comment\n")
            tag = {"name": "font-util-1.4.99999", "commit": {"id": "a" * 40}}
            with patch.object(libs, "latest_tag", side_effect=lambda url, *_: tag if url == source["url"] else None), \
                 patch.object(libs, "fetch_krb5", side_effect=[[version], archive]):
                libs.update(target)
            result = target.read_text()
            self.assertTrue(result.endswith("# keep this comment\n"))
            self.assertEqual(result.count("krb5-" + version), 3)
            self.assertIn(hashlib.sha256(archive).hexdigest(), result)
            self.assertIn(tag["name"], result)


def command(path, body):
    path.write_text("#!/bin/sh\nset -eu\n" + body)
    path.chmod(0o755)


def png(size, extra=b""):
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data
                + struct.pack(">I", zlib.crc32(name + data)))
    raw = b"\x00" * ((size * 3 + 1) * size)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
            + chunk(b"tEXt", b"Comment\x00" + extra) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


class StagingTests(unittest.TestCase):
    def test_ownership_icon_and_fresh_template(self):
        with tempfile.TemporaryDirectory() as work, chdir(work):
            path = Path(work)
            (path / "scripts").mkdir()
            (path / "scripts/upstream.py").write_text("open('max.rpm', 'xb').close()\n")
            card = Path("ru.max.Unofficial.metainfo.xml")
            original = (ROOT / card).read_bytes()
            card.write_bytes(original)
            (path / "small.png").write_bytes(png(16, b"x" * 2000))
            (path / "big.png").write_bytes(png(256))
            (path / "other.png").write_bytes(png(512))
            command(path / "rpm2cpio", "test -f ../max.rpm")
            command(path / "cpio", """
                mkdir -p usr/share/max/bin/max-service/lib64 usr/share/max/plugins/platforms
                touch usr/share/max/bin/max usr/share/max/plugins/platforms/libqxcb.so
                touch usr/share/max/bin/max-service/lib64/libpulsecommon-14.0.so
                chmod +x usr/share/max/bin/max
                mkdir -p usr/share/icons/hicolor/16x16/apps usr/share/icons/hicolor/256x256/apps
                /bin/cp "$FIXTURES/small.png" usr/share/icons/hicolor/16x16/apps/max.png
                /bin/cp "$FIXTURES/big.png" usr/share/icons/hicolor/256x256/apps/max.png
                /bin/cp "$FIXTURES/other.png" usr/share/icons/hicolor/256x256/apps/other.png
            """)
            command(path / "tar", 'case "$*" in *qt6*|*qt-headers*) exit 0 ;; *) exit 1 ;; esac')
            Path("payload").mkdir()
            Path("stage").mkdir()
            files = [Path(name) for name in ["payload/keep", "stage/keep", "max.rpm"]]
            for f in files:
                f.write_text("untouched")
            def prepare(version):
                return subprocess.run(["bash", ROOT / "scripts/prepare.sh"],
                                      env={"VERSION": version, "RPM_SHA": SHA, "FIXTURES": work,
                                           "TMPDIR": work, "PATH": work + ":/usr/bin:/bin"},
                                      capture_output=True, text=True)
            result = prepare(VERSION)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("MAX-P02", result.stderr)
            for f in files:
                self.assertEqual(f.read_text(), "untouched")
            Path("stage").rename("existing")
            for version in [VERSION, "26.47.0.90000"]:
                result = prepare(version)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(ET.parse(Path("stage") / card).find("releases/release").get("version"), version)
                self.assertEqual(Path("stage/ru.max.Unofficial.png").read_bytes(), png(256))
                self.assertEqual(card.read_bytes(), original)
                Path("stage").rename(version)
            self.assertEqual(Path("max.rpm").read_text(), "untouched")
            self.assertEqual(Path("payload/keep").read_text(), "untouched")


class PromotionTests(unittest.TestCase):
    def test_only_dispatched_run_can_promote(self):
        with tempfile.TemporaryDirectory() as work, chdir(work):
            cmd = Path(work)
            command(cmd / "git", """
                case "$*" in
                  'rev-parse HEAD') echo this ;;
                  'rev-parse HEAD^') echo parent ;;
                  'ls-remote origin refs/heads/main') echo parent ;;
                  'ls-remote origin refs/tags/verify/this') ;;
                  'push origin this:refs/tags/verify/this') ;;
                  'push origin this:refs/heads/main') touch promoted ;;
                  *) exit 1 ;;
                esac
            """)
            command(cmd / "gh", """
                case "$*" in
                  'api -X POST '*'/dispatches '*) echo 12 ;;
                  'run watch 12 '*) ;;
                  'api repos/{owner}/{repo}/actions/runs/12')
                    printf '{"id":%s,"head_sha":"this","head_branch":"verify/this","event":"workflow_dispatch","path":".github/workflows/trivy.yml","status":"completed","conclusion":"success"}' "$ID" ;;
                  *) exit 1 ;;
                esac
            """)
            for actual in [11, 12]:
                result = subprocess.run(["bash", ROOT / "scripts/verify-main.sh"],
                                        env={"ID": str(actual), "PATH": work + ":/usr/bin:/bin"},
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode == 0, actual == 12, result.stderr)
                self.assertEqual(Path("promoted").exists(), actual == 12)


if __name__ == "__main__":
    unittest.main()
