#!/usr/bin/env python3
"""Which of the program list's pairs the game draws with, counted over many replays on the PC.

  python3 tools/shader-usage.py growth <list.txt> <pass.pairs>...
  python3 tools/shader-usage.py report <list.txt> [--known <known.json>] <pass.pairs>...

<list.txt> is the output of `shader-list <rom> --code <code.elf>` (its P lines name the fragment
programs by the FNV-1a of their GLSL). A <pass.pairs> is what pica-replay appends to the file that
PICA_REPLAY_PAIR_LOG names, one line per pair and replay:
  pair <vertex glsl> instances <n> fragment <glsl> in <capture-dir>
n is 0 for the vertex program itself (a plain pair) and the variant's instances else (an instanced
pair), so the kinds are told apart without the vertex program's hash, whose text for the variant
depends on the GL. tools/scene-sweep.py passes its environment on, so one sweep with the variable
set makes one such file. To count what the app draws on the RG DS (--lever 24, the picture at 2x),
make the base and the sweeps with GUEST_LEVER=8 PICA_REPLAY_HUD=1 PICA_REPLAY_NATIVE=2.

`growth` prints one row per pass in the order given: the replays in it, the plain and instanced
pairs it drew, and how many of them no pass before it had. `report` adds the totals against the
list, every fragment program drawn that the list does not hold (with the replays it was met in) and
every vertex program met. --known holds the result against pairs seen elsewhere, a JSON object
whose keys are "plain <glsl>" and "inst <glsl>" and whose values list where each was seen; each
known pair that no pass drew is named.

A pair that no pass drew may still be drawn in play: a sweep reaches only the rooms, items and
enemies its runs met.
"""
import collections
import json
import re
import sys

LINE = re.compile(r"pair ([0-9a-f]{16}) instances (\d+) fragment ([0-9a-f]{16}) in (.*)")
KINDS = ("plain", "inst")


def die(why):
    sys.exit("shader-usage: " + why)


def read_list(path):
    """{fragment hash: its other fields} of a shader-list output."""
    with open(path) as f:
        rows = [line.split() for line in f if line.startswith("P ")]
    if not rows:
        die("no P line in " + path)
    return {w[1]: w[2:] for w in rows}


def read_pairs(path):
    """({(kind, fragment): [replays]}, {(kind, vertex)}, replays) of a pair log; a line of another
    form is an error, never left out."""
    pairs, vertex, runs = collections.defaultdict(list), set(), set()
    with open(path) as f:
        for n, line in enumerate(f, 1):
            m = LINE.fullmatch(line.rstrip("\n"))
            if m is None:
                die("%s:%d is not a pair line: %r" % (path, n, line[:80]))
            kind = KINDS[int(m[2]) != 0]
            pairs[kind, m[3]].append(m[4])
            vertex.add((kind, m[1]))
            runs.add(m[4])
    return pairs, vertex, runs


def growth(paths, out=sys.stdout):
    """Prints the growth table; returns the union of the passes' pairs and vertex programs."""
    seen, vertex = collections.defaultdict(list), set()
    out.write("pass\treplays\tplain\tinst\tnew plain\tnew inst\tall plain\tall inst\n")
    for path in paths:
        pairs, v, runs = read_pairs(path)
        count = lambda keys: [sum(1 for k, _ in keys if k == kind) for kind in KINDS]
        new = [p for p in pairs if p not in seen]
        for p, where in pairs.items():
            seen[p] += where
        vertex |= v
        name = path.rsplit("/", 1)[-1].removesuffix(".pairs")
        out.write("\t".join(map(str, [name, len(runs)] + count(pairs) + count(new) + count(seen)))
                  + "\n")
    return seen, vertex


def report(list_path, paths, known_path=None):
    listed = read_list(list_path)
    seen, vertex = growth(paths)
    of = lambda keys, kind: {f for k, f in keys if k == kind}
    frag = {f for _, f in seen}
    print("\nfragment programs drawn %d, listed %d of %d" % (len(frag), len(frag & set(listed)),
                                                           len(listed)))
    for kind in KINDS:
        s = of(seen, kind)
        print("%s pairs drawn %d, listed %d of %d" % (kind, len(s), len(s & set(listed)),
                                                      len(listed)))
    for kind, v in sorted(vertex):
        print("vertex program %s %s" % (kind, v))
    for f in sorted(frag - set(listed)):
        where = seen.get(("plain", f), []) + seen.get(("inst", f), [])
        print("not in the list: %s, %s, in %d replays, first %s"
              % (f, "+".join(k for k in KINDS if (k, f) in seen), len(set(where)), where[0]))
    if known_path is None:
        return
    with open(known_path) as fh:
        known = {tuple(k.split()): v for k, v in json.load(fh).items()}
    for kind in KINDS:
        k, s = of(known, kind), of(seen, kind)
        print("known %s pairs %d: drawn %d, missed %d" % (kind, len(k), len(k & s), len(k - s)))
        for f in sorted(k - s):
            print("  missed %s %s %s seen in %s" % (kind, f, " ".join(listed.get(f, ["unlisted"])[:4]),
                                                    ", ".join(known[kind, f][:3])))


def main(a):
    if len(a) >= 3 and a[0] == "growth":
        read_list(a[1])
        growth(a[2:])
    elif len(a) >= 5 and a[0] == "report" and a[2] == "--known":
        report(a[1], a[4:], a[3])
    elif len(a) >= 3 and a[0] == "report" and not a[2].startswith("--"):
        report(a[1], a[2:])
    else:
        die("usage:\n" + __doc__.split("\n\n")[1])


if __name__ == "__main__":
    main(sys.argv[1:])
