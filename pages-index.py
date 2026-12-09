#!/usr/bin/env python3
import html
import time
from pathlib import Path

root = Path("public_repo")


def human_size(n):
    value = float(n)
    for unit in ("", "K", "M", "G"):
        if value < 1024 or unit == "G":
            if unit == "":
                return str(int(value))
            return f"{value:.1f}{unit}"
        value /= 1024
    return str(n)


rows = [
    (
        "ru.max.Unofficial.flatpakref",
        "https://github.com/yrmuq/max-flatpak/releases/latest/download/ru.max.Unofficial.flatpakref",
        "-",
        "-",
        "файл для автообновления",
    ),
    (
        "MAX.flatpak",
        "https://github.com/yrmuq/max-flatpak/releases/latest/download/MAX.flatpak",
        "-",
        "-",
        "полный пакет, без автообновления",
    ),
]

descriptions = {
    "config": "настройки каталога",
    "summary": "список версий",
    "summary.sig": "подпись списка",
    ".nojekyll": "служебный файл",
}

for path in sorted(root.iterdir(), key=lambda item: item.name.lower()):
    if path.name == "index.html":
        continue
    stamp = time.strftime("%Y-%m-%d %H:%M", time.gmtime(path.stat().st_mtime))
    if path.is_dir():
        rows.append((path.name + "/", None, stamp, "-", "файлы для Flatpak, вручную не скачивать"))
    else:
        rows.append((path.name, path.name, stamp, human_size(path.stat().st_size), descriptions.get(path.name, "")))

body = [
    "<!DOCTYPE html>",
    '<html lang="ru">',
    " <head>",
    '  <meta charset="utf-8">',
    "  <title>Index of /max-flatpak</title>",
    " </head>",
    " <body>",
    "<h1>Index of /max-flatpak</h1>",
    "<p>Каталог обновлений MAX. Саму программу Flatpak забирает отсюда.</p>",
    "<table>",
    " <tr><th>Name</th><th>Last modified</th><th>Size</th><th>Description</th></tr>",
    ' <tr><th colspan="4"><hr></th></tr>',
]
for name, href, modified, size, description in rows:
    label = html.escape(name)
    shown = f'<a href="{html.escape(href, quote=True)}">{label}</a>' if href else label
    body.append(
        " <tr>"
        f"<td>{shown}</td>"
        f'<td align="right">{html.escape(modified)}&nbsp;</td>'
        f'<td align="right">{html.escape(size)}</td>'
        f"<td>{html.escape(description)}</td>"
        "</tr>"
    )
body.extend([
    ' <tr><th colspan="4"><hr></th></tr>',
    "</table>",
    "</body></html>",
    "",
])
(root / "index.html").write_text("\n".join(body), encoding="utf-8")
