#!/usr/bin/env python3
"""Bump bundled libraries inside their current series. Does not publish a release."""
import gzip
import hashlib
import http.client
import json
import re
import time
import urllib.request
import zlib
from pathlib import Path

YAML = Path("max-deps.yaml")
HEADERS = {"User-Agent": "max-flatpak-updater/1.0"}
text = YAML.read_text()


def fetch(url, timeout=60):
    req = urllib.request.Request(url, headers=HEADERS)
    with urllib.request.urlopen(req, timeout=timeout) as response:
        return response.read(), response.headers


def fetch_krb5(series, filename=""):
    sources = ("https://kerberos.org/dist", "https://web.mit.edu/kerberos/dist")
    for attempt in range(2):
        if attempt:
            time.sleep(3)
        for base in sources:
            url = f"{base}/krb5/{series}/{filename}"
            try:
                data, _ = fetch(url, timeout=60 if filename else 15)
                if filename:
                    if not gzip.decompress(data):
                        raise ValueError("empty archive")
                    return data
                page = data.decode("utf-8", "replace")
                versions = re.findall(rf"krb5-({re.escape(series)}\.\d+)\.tar\.gz", page)
                if not versions:
                    raise ValueError("no matching releases")
                return versions
            except (OSError, http.client.HTTPException, EOFError, zlib.error, ValueError) as error:
                print(f"MAX-K01: {url} (attempt {attempt + 1}): {error}", flush=True)
    raise RuntimeError(f"MAX-K02: all sources failed for krb5/{series}/{filename}")


def gitlab_project(url):
    path = url.removeprefix("https://gitlab.freedesktop.org/").removesuffix(".git")
    return urllib.request.quote(path, safe="")


def latest_tag(url, prefix, current):
    project = gitlab_project(url)
    tags = []
    page = "1"
    for _ in range(10):
        body, headers = fetch(
            f"https://gitlab.freedesktop.org/api/v4/projects/{project}/repository/tags"
            f"?order_by=updated&sort=desc&per_page=100&page={page}"
        )
        tags.extend(json.loads(body))
        next_page = headers.get("X-Next-Page", "").strip()
        if not next_page:
            break
        page = next_page

    best = None
    best_key = current
    for tag in tags:
        match = re.fullmatch(re.escape(prefix) + r"(\d+(?:\.\d+)*)", tag["name"])
        if not match:
            continue
        key = tuple(int(part) for part in match.group(1).split("."))
        if key[:2] == current[:2] and key > best_key:
            best_key = key
            best = tag
    return best


changed = False
for match in list(re.finditer(
    r"(url: (https://gitlab\.freedesktop\.org/\S+\.git)\n\s+commit: )([0-9a-f]+)(\n\s+tag: )(\S+)",
    text,
)):
    url, tag = match.group(2), match.group(5)
    prefix = re.sub(r"\d+(?:\.\d+)*$", "", tag)
    latest = latest_tag(url, prefix, tuple(map(int, tag[len(prefix):].split("."))))
    if latest is None or latest["name"] == tag:
        continue
    replacement = f"{match.group(1)}{latest['commit']['id']}{match.group(4)}{latest['name']}"
    text = text.replace(match.group(0), replacement, 1)
    changed = True
    print(f"{tag} -> {latest['name']}")

current = re.search(
    r"url: (https://kerberos\.org/dist/krb5/(\d+\.\d+)/krb5-(\d+\.\d+\.\d+)\.tar\.gz)\n\s+sha256: ([0-9a-f]+)",
    text,
)
if current:
    series, version = current.group(2), current.group(3)
    new_version = max(fetch_krb5(series), key=lambda value: tuple(map(int, value.split("."))))
    # shortcut: stay on this krb5 series, a new series needs a compiler check
    if tuple(map(int, new_version.split("."))) > tuple(map(int, version.split("."))):
        tarball = fetch_krb5(series, f"krb5-{new_version}.tar.gz")
        digest = hashlib.sha256(tarball).hexdigest()
        # Keep the source and its mirrors on the same verified archive.
        text = text.replace(f"krb5-{version}.tar.gz", f"krb5-{new_version}.tar.gz")
        text = text.replace(current.group(4), digest, 1)
        changed = True
        print(f"krb5 {version} -> {new_version}")

if changed:
    YAML.write_text(text)
else:
    print("no library updates")
