#!/usr/bin/env python3
"""Grade `romtool cfg` against the graph the fixture planted: an extra edge fails here as
loudly as a missing one.  cfg-check.py <code.cfg.json> <cci.cfg>
"""
import json
import sys


def main(argv):
    doc = json.load(open(argv[1]))
    nodes, edges, unresolved, seeds = {}, set(), {}, None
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
    print(f"cfg: {len(got)} node(s), {len(got_e)} edge(s), {len(got_u)} unresolved - "
          "exactly the planted graph")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
