#!/usr/bin/env python3
"""Checks tools/site-render.py: a good release fills every mark of site/index.html, and a release
that would leave a sample value or carries a bad fact stops the render (exit 1, no page written).

    python3 tests/tools/site-render-check.py <work-dir>
"""
import json, re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
work = Path(sys.argv[1]); work.mkdir(parents=True, exist_ok=True)
fail = 0

GOOD = {"repo": "someone/okarina-rgds", "file": "Okarina.apk", "size": 11534336,
        "sha256": "ab" * 32,
        "plus": {"file": "Okarina.sh", "size": 9437184, "sha256": "cd" * 32},
        "releases": [{"tag": "v0.2.0", "date": "2026-12-20", "prerelease": True, "notes": ["Second <one>."]},
                     {"tag": "v0.1.0", "date": "2026-12-10", "prerelease": True, "notes": ["First."]}]}


def run(rel, out):
    p = work / "rel.json"; p.write_text(json.dumps(rel))
    return subprocess.run([sys.executable, str(ROOT / "tools/site-render.py"), "--release", str(p), "--out", str(out)],
                          capture_output=True, text=True)


def check(ok, label):
    global fail
    print(("ok:   " if ok else "FAIL: ") + label)
    fail |= not ok


out = work / "good"
r = run(GOOD, out)
page = (out / "index.html").read_text() if r.returncode == 0 else ""
check(r.returncode == 0, "site-render: a good release renders")
check("OWNER/REPO" not in page and "Sample entry" not in page and "0" * 64 not in page,
      "site-render: no sample value is left in the page")
check('href="https://github.com/someone/okarina-rgds/releases/download/v0.2.0/Okarina.apk"' in page,
      "site-render: the download points at the newest release's asset by its tag (not /latest, which skips pre-releases)")
check('data-release="version">v0.2.0<' in page and 'data-release="size">11 MB<' in page
      and f'data-release="sha256">{"ab" * 32}<' in page, "site-render: version, size and hash come from the release")
check('href="https://github.com/someone/okarina-rgds/releases/download/v0.2.0/Okarina.sh"' in page
      and 'data-release="plussize">9.0 MB<' in page and f'data-release="plussha256">{"cd" * 32}<' in page,
      "site-render: the RG DS Plus's download, size and hash come from the release")
check(page.count('class="release"') == 2 and "Second &lt;one&gt;." in page and "20 December 2026" in page,
      "site-render: the changelog lists both releases, newest first, notes escaped")
check((out / "style.css").exists() and (out / "fonts").is_dir(), "site-render: the stylesheet and fonts are copied")
check(all((out / "images" / f"forest-{n}.webp").exists() for n in ("back", "mid", "near")),
      "site-render: the three forest layers are copied")
css = (ROOT / "site/style.css").read_text()
check(all(f'url("images/forest-{n}.webp")' in css for n in ("back", "mid", "near")),
      "site: the stylesheet names each forest layer by the path it is copied to")

check("Interpolation works with US Rev 1, European and Japanese copies." in page
      and "All three handhelds start at twice" in page,
      "site-render: launcher graphics options")
check("Install Okarina.apk" in page and "All files access" in page and "Install &amp; Play" in page
      and "builder" not in page.lower() and "#upgrade" not in page,
      "site-render: first-time Android installation")

# Render an older tag too, independently of the checkout that runs the renderer.
for release in GOOD["releases"]:
    tag = release["tag"]
    target = work / tag
    result = run({**GOOD, "releases": [release]}, target)
    rendered = (target / "index.html").read_text() if result.returncode == 0 else ""
    base = "https://github.com/" + GOOD["repo"]
    source = f'data-release-href="source" href="{base}/tree/{tag}"'
    for asset in (GOOD["file"], GOOD["plus"]["file"]):
        link = f'href="{base}/releases/download/{tag}/{asset}"'
        after_download = rendered.partition(link)[2].partition("</a>")[2].lstrip()
        check(after_download.startswith(f'<a class="quiet-link" {source}'),
              f"{asset} has adjacent sources for {tag}")
    check(rendered.count(source) == 4 and f'href="{base}/blob/{tag}/LICENSE"' in rendered
          and "/main/" not in rendered, f"all source and licence links follow {tag}")

bad_cases = {
    "a short hash": {**GOOD, "sha256": "ab"},
    "no releases": {**GOOD, "releases": []},
    "a tag that is not vX.Y.Z": {**GOOD, "releases": [{"tag": "latest", "date": "2026-12-10", "notes": []}]},
    "a repo that is not owner/name": {**GOOD, "repo": "javascript:alert(1)"},
    "a file that is not an .apk": {**GOOD, "file": "game.cci"},
    "no RG DS Plus file": {k: v for k, v in GOOD.items() if k != "plus"},
    "a short RG DS Plus hash": {**GOOD, "plus": {**GOOD["plus"], "sha256": "cd"}},
}
for label, rel in bad_cases.items():
    o = work / re.sub(r"\W+", "-", label)
    r = run(rel, o)
    check(r.returncode == 1 and not o.exists(), f"site-render: {label} stops the render, nothing written")

sys.exit(1 if fail else 0)
