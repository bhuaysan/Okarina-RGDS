#!/usr/bin/env python3
"""tools/shader-usage.py on a synthetic list and pair logs: plain and instanced pairs told apart,
each pass's new pairs counted against the passes before it, a fragment program the list does not
hold named, a known pair no pass drew named, and a malformed line refused rather than left out.

usage: shader-usage-check.py <work dir>; last line "SHADER USAGE CHECK: PASS <n> cases" or FAIL.
"""
import json
import os
import shutil
import subprocess
import sys

TOOL = "tools/shader-usage.py"
V, I = "1" * 16, "2" * 16                     # the vertex program and its variant
A, B, C, X = "a" * 16, "b" * 16, "c" * 16, "e" * 16   # X is not in the list
cases, fails = 0, []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append(name + (": " + detail if detail else ""))


def tool(*args):
    r = subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def pair(vertex, n, fragment, run):
    return "pair %s instances %d fragment %s in %s\n" % (vertex, n, fragment, run)


work = sys.argv[1]
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work)
at = lambda name: os.path.join(work, name)


def write(name, text):
    with open(at(name), "w") as f:
        f.write(text)
    return at(name)


lst = write("list.txt", "shader-list: 3 programs\n" + "".join(
    "P %s fog0 af1 count0 lit0 st=0\n" % f for f in (A, B, C)))
one = write("one.pairs", pair(V, 0, A, "/w/e1/cap") + pair(I, 32, A, "/w/e1/cap")
            + pair(V, 0, A, "/w/e 2/cap"))
two = write("two.pairs", pair(V, 0, A, "/w/e3/cap") + pair(V, 0, B, "/w/e3/cap")
            + pair(V, 0, X, "/w/e4/cap"))
known = write("known.json", json.dumps({"plain " + A: ["r1"], "plain " + C: ["r2"],
                                        "inst " + B: ["r3"]}))

rc, out, err = tool("growth", lst, one, two)
rows = [line.split("\t") for line in out.splitlines()]
check("growth, the first pass", rc == 0 and rows[1] == ["one", "2", "1", "1", "1", "1", "1", "1"], out)
check("growth, only what is new", rows[2:] == [["two", "2", "3", "0", "2", "0", "3", "1"]], out)

rc, out, err = tool("report", lst, "--known", known, one, two)
check("report totals", "fragment programs drawn 3, listed 2 of 3" in out
      and "plain pairs drawn 3, listed 2 of 3" in out
      and "inst pairs drawn 1, listed 1 of 3" in out, out)
check("an unlisted program is named", "not in the list: %s, plain, in 1 replays, first /w/e4/cap" % X
      in out, out)
check("both vertex programs", "vertex program plain " + V in out and "vertex program inst " + I in out)
check("missed known pairs are named", "known plain pairs 2: drawn 1, missed 1" in out
      and "missed plain %s fog0" % C in out and "missed inst %s fog0" % B in out, out)

bad = write("bad.pairs", pair(V, 0, A, "/w/e1/cap") + "pair 12 instances\n")
rc, out, err = tool("growth", lst, bad)
check("a malformed line is refused", rc != 0 and "bad.pairs:2" in err, err)
rc, out, err = tool("growth", write("empty.txt", "no list\n"), one)
check("a list without programs is refused", rc != 0 and "no P line" in err, err)

for f in fails:
    print("FAIL: " + f)
print("SHADER USAGE CHECK: %s" % ("PASS %d cases" % cases if not fails else "FAIL"))
sys.exit(1 if fails else 0)
