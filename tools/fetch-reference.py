#!/usr/bin/env python3
"""Fetch 3dbrew.org pages into docs/reference/.

Implements the narrow exception to AGENTS.md bootstrap item 5: reference pages may be
added to docs/reference/ only from 3dbrew.org, only through this script, and only on the
owner's or integrator's request. Agents still read 3DS facts only from docs/reference/;
every other source stays forbidden (AGENTS.md section 0).

Usage: python3 tools/fetch-reference.py [--force] [--from-file LIST] [TITLE ...]
Exit status is nonzero if any page is missing or fails.
"""
import argparse
import os
import socket
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ALLOWED_HOSTS = {"www.3dbrew.org", "3dbrew.org"}
USER_AGENT = "oot3ds-reference-fetch/1"
DELAY_S = 2.0
TIMEOUT_S = 30
OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "reference")
MISSING_MARK = b"There is currently no text in this page"


# Prefer IPv4: some hosts have a dead IPv6 route and each request then stalls for 60 s.
_getaddrinfo = socket.getaddrinfo


def _ipv4_first(*args, **kw):
    res = _getaddrinfo(*args, **kw)
    return sorted(res, key=lambda r: r[0] != socket.AF_INET)


socket.getaddrinfo = _ipv4_first


class AllowlistRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        u = urllib.parse.urlparse(newurl)
        if u.scheme != "https" or u.hostname not in ALLOWED_HOSTS:
            raise urllib.error.URLError("redirect to disallowed host refused: %s" % newurl)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def filename(title):
    return title.replace(":", "_").replace("/", "_") + " - 3dbrew.html"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("titles", nargs="*")
    ap.add_argument("--from-file", help="file with one title per line (# comments allowed)")
    ap.add_argument("--force", action="store_true", help="overwrite existing files")
    a = ap.parse_args()
    titles = list(a.titles)
    if a.from_file:
        with open(a.from_file, encoding="utf-8") as f:
            titles += [l.strip() for l in f if l.strip() and not l.lstrip().startswith("#")]
    if not titles:
        ap.error("no titles given")

    opener = urllib.request.build_opener(AllowlistRedirect)
    bad = 0
    first = True
    for title in titles:
        path = os.path.normpath(os.path.join(OUT_DIR, filename(title)))
        if os.path.exists(path) and not a.force:
            print("exists: %s (use --force)" % path)
            continue
        if not first:
            time.sleep(DELAY_S)
        first = False
        url = "https://www.3dbrew.org/wiki/" + urllib.parse.quote(title.replace(" ", "_"), safe=":/")
        if urllib.parse.urlparse(url).hostname not in ALLOWED_HOSTS:
            print("refused: %s" % url)
            bad += 1
            continue
        req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        try:
            with opener.open(req, timeout=TIMEOUT_S) as r:
                if urllib.parse.urlparse(r.geturl()).hostname not in ALLOWED_HOSTS:
                    print("refused: final host of %s" % title)
                    bad += 1
                    continue
                body = r.read()
        except urllib.error.HTTPError as e:
            print("missing: %s" % title if e.code == 404 else "error: %s (HTTP %d)" % (title, e.code))
            bad += 1
            continue
        except (urllib.error.URLError, OSError) as e:
            print("error: %s (%s)" % (title, e))
            bad += 1
            continue
        if MISSING_MARK in body:
            print("missing: %s" % title)
            bad += 1
            continue
        with open(path, "wb") as f:
            f.write(body)
        print("saved: %s (%d B)" % (os.path.relpath(path), len(body)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
