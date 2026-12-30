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

import yaml

YAML = Path("max-deps.yaml")
HEADERS = {"User-Agent": "max-flatpak-updater/1.0"}
GIT_MODULES = {"xorg-font-util", "libfontenc", "libXmu", "libXaw", "libXRes"}
BAD_SOURCE = "MAX-K03: missing or invalid bundled library specification"
BAD_TAGS = "MAX-K04: invalid or incomplete GitLab tag list"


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
        try:
            batch = json.loads(body)
        except ValueError as error:
            raise ValueError(BAD_TAGS) from error
        if (not isinstance(batch, list) or not batch
                or not all(isinstance(t, dict) and isinstance(t.get("name"), str) for t in batch)):
            raise ValueError(BAD_TAGS)
        tags.extend(batch)
        next_page = headers.get("X-Next-Page", "").strip()
        if not next_page:
            break
        if not next_page.isdecimal() or int(next_page) <= int(page):
            raise ValueError(BAD_TAGS)
        page = next_page
    else:
        raise ValueError(BAD_TAGS)

    best = None
    best_key = current
    for tag in tags:
        match = re.fullmatch(re.escape(prefix) + r"(\d+\.\d+\.\d+)", tag["name"])
        if not match:
            continue
        key = tuple(int(part) for part in match.group(1).split("."))
        if key[:2] == current[:2] and key > best_key:
            best_key = key
            best = tag
    return best


def number(version):
    return tuple(map(int, version.split(".")))


def sources(document):
    entries = {}
    for module in document["modules"]:
        name = module["name"]
        if name in entries or len(module["sources"]) != 1:
            raise ValueError(BAD_SOURCE)
        entries[name] = module["sources"][0]
    if set(entries) != GIT_MODULES | {"krb5"}:
        raise ValueError(BAD_SOURCE)
    for name in GIT_MODULES:
        item = entries[name]
        if (item["type"] != "git"
                or not re.fullmatch(r"https://gitlab\.freedesktop\.org/xorg/[a-z]+/[a-z]+\.git", item["url"])
                or not re.fullmatch("[0-9a-f]{40}", item["commit"])
                or not re.fullmatch(r"[a-zA-Z-]+\d+\.\d+\.\d+", item["tag"])):
            raise ValueError(BAD_SOURCE)
    krb = entries["krb5"]
    if (krb["type"] != "archive" or not re.fullmatch("[0-9a-f]{64}", krb["sha256"])
            or not re.fullmatch(r"https://kerberos\.org/dist/krb5/(\d+\.\d+)/krb5-\1\.\d+\.tar\.gz", krb["url"])):
        raise ValueError(BAD_SOURCE)
    return entries


def update(path):
    text = path.read_text()
    document = yaml.safe_load(text)
    try:
        entries = sources(document)
    except (KeyError, TypeError, IndexError) as error:
        raise ValueError(BAD_SOURCE) from error
    changes = {}
    for name in sorted(GIT_MODULES):
        source = entries[name]
        tag = source["tag"]
        prefix = re.sub(r"\d+(?:\.\d+)*$", "", tag)
        latest = latest_tag(source["url"], prefix, number(tag[len(prefix):]))
        if latest is not None:
            candidate = latest.get("commit")
            commit = candidate.get("id") if isinstance(candidate, dict) else None
            if not isinstance(commit, str) or not re.fullmatch("[0-9a-f]{40}", commit):
                raise ValueError(BAD_TAGS)
            changes[source["commit"]] = commit
            changes[tag] = latest["name"]
            source.update(commit=commit, tag=latest["name"])
            print(f"{tag} -> {source['tag']}")

    krb = entries["krb5"]
    series, filename = krb["url"].split("/")[-2:]
    version = filename.removeprefix("krb5-").removesuffix(".tar.gz")
    # shortcut: stay on this krb5 series, a new series needs a compiler check
    newest = max(fetch_krb5(series), key=number)
    if number(newest) > number(version):
        new_file = f"krb5-{newest}.tar.gz"
        digest = hashlib.sha256(fetch_krb5(series, new_file)).hexdigest()
        changes[krb["sha256"]] = digest
        krb["sha256"] = digest
        for url in [krb["url"], *krb.get("mirror-urls", [])]:
            if not url.endswith("/" + filename):
                raise ValueError(BAD_SOURCE)
            changes[url] = url.removesuffix(filename) + new_file
        krb["url"] = changes[krb["url"]]
        if "mirror-urls" in krb:
            krb["mirror-urls"] = [changes[url] for url in krb["mirror-urls"]]
        print(f"krb5 {version} -> {newest}")

    print(f"Checked {len(entries)} bundled libraries")
    if not changes:
        print("no library updates")
        return
    # Change only parsed scalar tokens, preserving comments, ordering and quoting.
    for token in reversed(list(yaml.scan(text))):
        if isinstance(token, yaml.ScalarToken) and token.value in changes:
            quote = token.style or ""
            start, end = token.start_mark.index, token.end_mark.index
            text = text[:start] + quote + changes[token.value] + quote + text[end:]
    if yaml.safe_load(text) != document:
        raise ValueError(BAD_SOURCE)
    path.write_text(text)


if __name__ == "__main__":
    update(YAML)
