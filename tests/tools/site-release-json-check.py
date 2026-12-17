#!/usr/bin/env python3
"""Checks tools/site-release-json.py on synthetic GitHub release lists: drafts are skipped, the
newest published release's APK and Okarina.sh give file, size and hash, the notes come from
"## Notes", and a release without exactly one APK or Okarina.sh, or an --apk or --plus that is not
its asset, stops with exit 1.

    python3 tests/tools/site-release-json-check.py <work-dir>
"""
import hashlib, json, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
work = Path(sys.argv[1]); work.mkdir(parents=True, exist_ok=True)
fail = 0

apk = work / "b-v0.2.0.apk"; apk.write_bytes(b"synthetic apk bytes")
SIZE = apk.stat().st_size
plus = work / "plus" / "Okarina.sh"; plus.parent.mkdir(exist_ok=True); plus.write_bytes(b"synthetic plus package")
PSIZE = plus.stat().st_size


def rel(tag, date, assets, body="", draft=False):
    return {"tag_name": tag, "published_at": f"{date}T10:00:00Z", "prerelease": True, "draft": draft,
            "body": body, "assets": [{"name": n, "size": s} for n, s in assets]}


GOOD = [rel("v0.3.0", "2026-12-30", [("b-v0.3.0.apk", 1)], draft=True),
        rel("v0.2.0", "2026-12-20", [("b-v0.2.0.apk", SIZE), ("Okarina.sh", PSIZE), ("SHA256SUMS", 9)],
            "Intro.\n\n## Notes\n\n- Second one.\n- Also this.\n\n## Other\n\n- not a note\n"),
        rel("v0.1.0", "2026-12-10", [("b-v0.1.0.apk", 5)], "No notes heading.\n- loose bullet\n")]


def run(releases, apk_path, plus_path=plus):
    p = work / "releases.json"; p.write_text(json.dumps(releases))
    out = work / "release.json"
    out.unlink(missing_ok=True)
    r = subprocess.run([sys.executable, str(ROOT / "tools/site-release-json.py"), "--repo", "someone/okarina",
                        "--releases", str(p), "--apk", str(apk_path), "--plus", str(plus_path), "--out", str(out)],
                       capture_output=True, text=True)
    return r, (json.loads(out.read_text()) if out.exists() else None)


def check(ok, label):
    global fail
    print(("ok:   " if ok else "FAIL: ") + label)
    fail |= not ok


r, j = run(GOOD, apk)
check(r.returncode == 0 and j is not None, "site-release-json: a good release list gives a release.json")
j = j or {}
check([x["tag"] for x in j.get("releases", [])] == ["v0.2.0", "v0.1.0"], "site-release-json: drafts are skipped")
check(j.get("file") == "b-v0.2.0.apk" and j.get("size") == SIZE
      and j.get("sha256") == hashlib.sha256(apk.read_bytes()).hexdigest(),
      "site-release-json: file, size and hash are the newest release's APK")
check(j.get("plus") == {"file": "Okarina.sh", "size": PSIZE,
                        "sha256": hashlib.sha256(plus.read_bytes()).hexdigest()},
      "site-release-json: the RG DS Plus's file, size and hash are the newest release's Okarina.sh")
check(j.get("releases", [{}])[0].get("notes") == ["Second one.", "Also this."]
      and j.get("releases", [{}, {}])[1].get("notes") == [],
      "site-release-json: notes are the bullets under ## Notes only")
check(j.get("releases", [{}])[0].get("date") == "2026-12-20", "site-release-json: the date is the publish day")

two = [rel("v0.2.0", "2026-12-20", [("b-v0.2.0.apk", SIZE), ("x.apk", 3), ("Okarina.sh", PSIZE)])]
r, j = run(two, apk)
check(r.returncode == 1 and j is None, "site-release-json: two APK assets stop with nothing written")

other = work / "b-v0.1.0.apk"; other.write_bytes(b"x" * 5)
r, j = run(GOOD, other)
check(r.returncode == 1 and j is None, "site-release-json: an --apk that is not the newest asset stops")

noplus = [rel("v0.2.0", "2026-12-20", [("b-v0.2.0.apk", SIZE)])]
r, j = run(noplus, apk)
check(r.returncode == 1 and j is None, "site-release-json: a release without Okarina.sh stops")

wrong = work / "wrong" / "Okarina.sh"; wrong.parent.mkdir(exist_ok=True); wrong.write_bytes(b"y")
r, j = run(GOOD, apk, wrong)
check(r.returncode == 1 and j is None, "site-release-json: a --plus that is not the newest asset stops")

r, j = run([GOOD[0]], apk)
check(r.returncode == 1 and j is None, "site-release-json: only drafts stop")

sys.exit(1 if fail else 0)
