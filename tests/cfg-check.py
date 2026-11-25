#!/usr/bin/env python3
"""Grade `romtool cfg` against the graph the fixture planted: an extra edge fails here as
loudly as a missing one.  cfg-check.py <code.cfg.json> <cci.cfg>

The sidecar's `probe` lines name the properties the graph must show, and each is checked
in both directions: a block-ending form that goes missing (no `unresolved` entry, no
edge) fails, and one that is fabricated where the fixture planted a hint fails too. Each
probe also prints its verdict, so the gate's own output carries the evidence.
"""
import json
import sys


def main(argv):
    doc = json.load(open(argv[1]))
    nodes, edges, unresolved, seeds, probes = {}, set(), {}, None, []
    for line in open(argv[2]):
        f = line.split()
        if not f:
            continue
        if f[0] == "seeds":
            seeds = f[1]
        elif f[0] == "edge":
            edges.add((int(f[1], 16), int(f[2], 16), f[3]))
        elif f[0] == "node":
            nodes[int(f[1], 16)] = (int(f[2]), int(f[3]), f[4])
        elif f[0] == "probe":
            probes.append((f[1], f[2:]))
        else:
            unresolved[int(f[1], 16)] = f[2]
    got = {int(n["vaddr"], 16): (n["size"], n["instructions"], n["terminator"])
           for n in doc["nodes"]}
    assert got == nodes and len(got) == len(doc["nodes"]), "the node set differs"
    got_e = {(int(e["from"], 16), int(e["to"], 16), e["kind"]) for e in doc["edges"]}
    assert got_e == edges, f"edges differ at {sorted(got_e ^ edges)}"
    got_u = {int(u["vaddr"], 16): u["reason"] for u in doc["unresolved"]}
    assert got_u == unresolved, f"unresolved differs at {sorted(set(got_u) ^ set(unresolved))}"
    assert doc["seeds"]["source"] == seeds, f"seeds {doc['seeds']['source']} != {seeds}"

    # The named forms, one at a time: an off-by-one in a total would hide a swap between
    # two classes, and an address that moved would pass a count.
    want_ldr = [int(a, 16) for what, args in probes if what == "ldr-pc" for a in args]
    got_ldr = [a for a, why in got_u.items() if why == "ldr-pc"]
    assert sorted(got_ldr) == sorted(want_ldr), \
        f"ldr-pc entries {sorted(got_ldr)} != planted {sorted(want_ldr)}"
    for a in want_ldr:
        print(f"probe ldr-pc {a:#010x}: unresolved, reason ldr-pc")
    for a in [int(args[0], 16) for what, args in probes if what == "hint"]:
        assert a not in got_u, f"a prefetch hint at {a:#x} was reported as a jump"
        assert a in got, f"the hint block at {a:#x} was not walked"
        # A node's terminator names its last instruction, so "the hint did not end the
        # block" is a size fact: the block it starts ran past it.
        assert got[a][0] > 4, f"the block at {a:#x} ended at the hint itself"
        print(f"probe hint {a:#010x}: block runs through it, no entry, no edge")
    for what, args in probes:
        if what != "call":
            continue
        frm, to = (int(x, 16) for x in args)
        calls = sorted(e for e in got_e if e[2] == "call" and e[1] == to)
        assert calls == [(frm, to, "call")], \
            f"the call at {frm:#x} -> {to:#x} is not exactly one call edge: {calls}"
        print(f"probe call {frm:#010x} -> {to:#010x}: one call edge")
    for what, args in probes:
        if what != "reason":
            continue
        at, why = int(args[0], 16), args[1]
        assert got_u.get(at) == why, f"{at:#x} is {got_u.get(at)!r}, not {why!r}"
        print(f"probe reason {at:#010x}: {why}")
    # A block is named here by its last instruction, which is what the fixture plants.
    last = {start + size - 4: start for start, (size, _, _) in got.items()}
    for what, args in probes:
        if what not in ("falls", "stops"):
            continue
        at = int(args[0], 16)
        assert at in last, f"no block ends at {at:#x}"
        out = sorted(e for e in got_e if e[0] == last[at])
        if what == "falls":
            to = int(args[1], 16)
            assert (last[at], to, "fallthrough") in out, \
                f"the block ending at {at:#x} does not fall through to {to:#x}: {out}"
            print(f"probe falls {at:#010x} -> {to:#010x}: fallthrough edge")
        else:
            assert not out, f"the unconditional end at {at:#x} has a way on: {out}"
            print(f"probe stops {at:#010x}: no outgoing edge")
    print(f"cfg: {len(got)} node(s), {len(got_e)} edge(s), {len(got_u)} unresolved, "
          f"{len(probes)} probe(s) - exactly the planted graph")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
