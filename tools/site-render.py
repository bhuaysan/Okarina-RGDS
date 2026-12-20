#!/usr/bin/env python3
"""Render the download page (site/) with the facts of a published release.

    python3 tools/site-render.py --release release.json --out build/site

release.json (written by the release workflow from the GitHub release):
    {
      "repo": "owner/name",
      "file": "okarina-rgds-builder.apk",
      "size": 11534336,                  # bytes of the APK
      "sha256": "<64 hex>",
      "plus": {"file": "Okarina.sh", "size": 9437184, "sha256": "<64 hex>"},   # the RG DS Plus's
      "releases": [                      # newest first
        {"tag": "v0.1.0", "date": "2026-12-09", "prerelease": true, "notes": ["...", "..."]}
      ]
    }

Every value the page marks with data-release / data-release-href / data-release-list is
replaced; a mark left unreplaced, a malformed hash or an empty release list stops the render
with exit 1, so sample values in site/index.html can never be published.
"""
import argparse, datetime, html, json, re, shutil, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"


def fail(msg):
    print(f"site-render: {msg}", file=sys.stderr)
    sys.exit(1)


def size_text(n):
    mb = n / (1024 * 1024)
    return f"{mb:.0f} MB" if mb >= 10 else f"{mb:.1f} MB"


def date_text(iso):
    d = datetime.date.fromisoformat(iso)
    return f"{d.day} {d.strftime('%B')} {d.year}"


def render(page, rel):
    repo = rel.get("repo", "")
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repo):
        fail(f"repo must be owner/name, got {repo!r}")
    if not re.fullmatch(r"[0-9a-f]{64}", rel.get("sha256", "")):
        fail("sha256 must be 64 lowercase hex digits")
    if not re.fullmatch(r"[A-Za-z0-9_.-]+\.apk", rel.get("file", "")):
        fail("file must be an .apk name")
    if not isinstance(rel.get("size"), int) or rel["size"] <= 0:
        fail("size must be a positive byte count")
    plus = rel.get("plus") or {}
    if plus.get("file") != "Okarina.sh":
        fail("plus.file must be Okarina.sh")
    if not re.fullmatch(r"[0-9a-f]{64}", plus.get("sha256", "")):
        fail("plus.sha256 must be 64 lowercase hex digits")
    if not isinstance(plus.get("size"), int) or plus["size"] <= 0:
        fail("plus.size must be a positive byte count")
    releases = rel.get("releases") or []
    if not releases:
        fail("releases is empty")
    for r in releases:
        if not re.fullmatch(r"v\d+\.\d+\.\d+", r.get("tag", "")):
            fail(f"tag must be vX.Y.Z, got {r.get('tag')!r}")
        datetime.date.fromisoformat(r.get("date", ""))
    latest = releases[0]
    gh = f"https://github.com/{repo}"

    text = {
        "version": latest["tag"],
        "channel": "pre-release" if latest.get("prerelease") else "",
        "size": size_text(rel["size"]),
        "file": rel["file"],
        "sha256": rel["sha256"],
        "plusfile": plus["file"],
        "plussize": size_text(plus["size"]),
        "plussha256": plus["sha256"],
    }
    hrefs = {
        # The tag's own asset URL: /releases/latest skips pre-releases and answers 404 while
        # every release is one (observed 2026-12-10: 404 on /latest, 302 on the tag URL of v0.0.1).
        "download": f"{gh}/releases/download/{latest['tag']}/{rel['file']}",
        "plusdownload": f"{gh}/releases/download/{latest['tag']}/{plus['file']}",
        "notes": f"{gh}/releases/tag/{latest['tag']}",
        "all": f"{gh}/releases",
        "source": f"{gh}/tree/{latest['tag']}",
        "license": f"{gh}/blob/{latest['tag']}/LICENSE",
    }

    def put_text(m):
        key = m.group(2)
        if key not in text:
            fail(f"unknown data-release key {key!r}")
        return f"{m.group(1)}{html.escape(text[key])}{m.group(3)}"

    page = re.sub(r'(<[a-z]+[^>]*\bdata-release="([a-z0-9]+)"[^>]*>)[^<]*(</)', put_text, page)

    def put_href(m):
        key = m.group(1)
        if key not in hrefs:
            fail(f"unknown data-release-href key {key!r}")
        return f'data-release-href="{key}" href="{html.escape(hrefs[key])}"'

    page = re.sub(r'data-release-href="([a-z0-9]+)" href="[^"]*"', put_href, page)

    items = []
    for r in releases:
        notes = "".join(f"<li>{html.escape(n)}</li>" for n in r.get("notes", []) if n.strip())
        items.append(
            f'<li class="release"><h3><span>{html.escape(r["tag"])}</span> '
            f'<time datetime="{r["date"]}">{date_text(r["date"])}</time></h3>'
            + (f"<ul>{notes}</ul>" if notes else "") + "</li>")
    page, n = re.subn(r"(<ol class=\"releases\" data-release-list>).*?(</ol>)",
                      lambda m: m.group(1) + "".join(items) + m.group(2), page, flags=re.S)
    if n != 1:
        fail("the page has no single release list")

    # Every mark must now carry a release value, none a sample.
    if "OWNER/REPO" in page or "Sample entry" in page:
        fail("a sample value is left in the page")
    if re.search(r'data-release="[a-z0-9]+">0{64}<', page):
        fail("the sample hash is left in the page")
    page = re.sub(r"<!-- Values marked data-release.*?-->\n", "", page, flags=re.S)
    page = page.replace(" <span data-release=\"channel\"></span>", "")
    return page


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    rel = json.loads(a.release.read_text())
    page = render((SITE / "index.html").read_text(), rel)
    if a.out.exists():
        shutil.rmtree(a.out)
    shutil.copytree(SITE, a.out, ignore=shutil.ignore_patterns("*.sample.json"))
    (a.out / "index.html").write_text(page)
    print(f"site-render: {a.out}/index.html for {rel['releases'][0]['tag']}")


if __name__ == "__main__":
    main()
