#!/usr/bin/env python3
"""verdict.py — read the verdict out of a `vibe --output json` transcript.

The first version of the loop piped the whole transcript through
`grep -o 'VERDICT: [a-z-]*' | head -1`. That transcript contains the *prompt*,
and the prompt lists the three permitted verdicts as examples — so the first
match was always `VERDICT: accept`, lifted out of the instructions, whether or
not the reviewer ever answered. A falsifier that ran out of budget and said
nothing was therefore reported as an acceptance.

This reads the answer channel only: `role: assistant` messages. It prints one
exact verdict line and nothing else:

    VERDICT: accept
    VERDICT: accept-with-fixes
    VERDICT: reject
    VERDICT: none        no assistant message carried a verdict
    VERDICT: ambiguous   the answer carried more than one distinct verdict

`none` and `ambiguous` are refusals at the call site, never acceptances.

Usage: tools/verdict.py FILE      (exit 0 for any parse, 2 for unusable input)
"""

import json
import re
import sys

VERDICTS = ("accept", "accept-with-fixes", "reject")
PATTERN = re.compile(r"VERDICT:\s*(accept-with-fixes|accept|reject)\b")


def text_of(content):
    if isinstance(content, str):
        return content
    parts = []
    for block in content or []:
        if isinstance(block, dict) and block.get("type") == "text":
            parts.append(block.get("text", ""))
    return "\n".join(parts)


def answer_text(entries):
    """Everything the *model* said, in order — never the prompt."""
    said = []
    for entry in entries:
        if isinstance(entry, dict) and entry.get("type") == "message" \
                and entry.get("role") == "assistant":
            said.append(text_of(entry.get("content")))
    return "\n".join(said)


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: verdict.py FILE\n")
        return 2
    try:
        with open(argv[1], "r", encoding="utf-8", errors="replace") as fh:
            raw = fh.read()
    except OSError as exc:
        sys.stderr.write(f"verdict.py: cannot read {argv[1]}: {exc}\n")
        return 2

    try:
        entries = json.loads(raw)
    except json.JSONDecodeError:
        # A non-JSON transcript is a harness fault, not a verdict.
        sys.stderr.write("verdict.py: transcript is not JSON\n")
        return 2
    if not isinstance(entries, list):
        sys.stderr.write("verdict.py: transcript is not a list of entries\n")
        return 2

    found = PATTERN.findall(answer_text(entries))
    distinct = set(found)
    if not found:
        print("VERDICT: none")
    elif len(distinct) > 1:
        print("VERDICT: ambiguous")
    else:
        print(f"VERDICT: {found[-1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
