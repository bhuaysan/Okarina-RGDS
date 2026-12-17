#!/usr/bin/env python3
"""Write the release.json that tools/site-render.py reads, from the repository's GitHub releases.

    python3 tools/site-release-json.py --repo owner/name --releases releases.json \
        --apk <downloaded builder APK> --plus <downloaded Okarina.sh> --out release.json

releases.json is the answer of `gh api repos/<owner>/<name>/releases` (newest first). Drafts are
skipped. The newest published release must carry exactly one .apk asset, and --apk must be that
asset (same name and size): its SHA-256 is what the page prints. The same holds for the RG DS
Plus's Okarina.sh (tools/linux/package.sh) and --plus. A release's notes are the
"- " bullets under its "## Notes" heading; a release without one lists no notes.
Exit 1 when a fact is missing, so the Pages workflow publishes nothing rather than a wrong page.
"""
import argparse, hashlib, json, re, sys
from pathlib import Path


def fail(msg):
    print(f"site-release-json: {msg}", file=sys.stderr)
    sys.exit(1)


def notes_of(body):
    notes, inside = [], False
    for line in (body or "").splitlines():
        if line.startswith("## "):
            inside = line[3:].strip().lower() == "notes"
            continue
        if inside and line.startswith("- "):
            notes.append(line[2:].strip())
    return notes


def asset_of(latest, name, path):
    found = [a for a in latest.get("assets", []) if a.get("name") == name]
    if len(found) != 1:
        fail(f"{latest.get('tag_name')} has {len(found)} {name} assets, expected 1")
    if path.name != name or path.stat().st_size != found[0]["size"]:
        fail(f"--plus is not {name} ({found[0]['size']} bytes)")
    return {"file": name, "size": found[0]["size"], "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}


def build(repo, releases, apk, plus):
    published = [r for r in releases if not r.get("draft")]
    if not published:
        fail("the repository has no published release")
    latest = published[0]
    apks = [a for a in latest.get("assets", []) if a.get("name", "").endswith(".apk")]
    if len(apks) != 1:
        fail(f"{latest.get('tag_name')} has {len(apks)} .apk assets, expected 1")
    asset = apks[0]
    if apk.name != asset["name"] or apk.stat().st_size != asset["size"]:
        fail(f"--apk is not {asset['name']} ({asset['size']} bytes)")
    return {
        "repo": repo,
        "file": asset["name"],
        "size": asset["size"],
        "sha256": hashlib.sha256(apk.read_bytes()).hexdigest(),
        "plus": asset_of(latest, "Okarina.sh", plus),
        "releases": [{"tag": r["tag_name"], "date": r["published_at"][:10],
                      "prerelease": bool(r.get("prerelease")), "notes": notes_of(r.get("body"))}
                     for r in published],
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--releases", required=True, type=Path)
    ap.add_argument("--apk", required=True, type=Path)
    ap.add_argument("--plus", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", a.repo):
        fail(f"repo must be owner/name, got {a.repo!r}")
    rel = build(a.repo, json.loads(a.releases.read_text()), a.apk, a.plus)
    a.out.write_text(json.dumps(rel, indent=2) + "\n")
    print(f"site-release-json: {rel['releases'][0]['tag']}, {rel['file']}, {len(rel['releases'])} release(s)")


if __name__ == "__main__":
    main()
