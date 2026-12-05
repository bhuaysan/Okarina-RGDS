"""The import screen's refusals (GameImport.java) against the builder window's
(builder/oot3d_builder/gui.py, T[lang]["refuse"]), ROADMAP item 144: the same kind gets the same
two lines in English and German, and a refusal screen has gui.py's "rejected_title". Where the app
has no console or picker, its second line is its own (EXCEPT). Reads GameImportTest's dump on stdin; gui.py is parsed, not imported (no PySide6).
Prints "IMPORT WORDS: PASS <n> lines" or each difference."""
import ast
import sys

EXCEPT = {("en", "unreadable", 2), ("de", "unreadable", 2), ("en", "encrypted", 2),
          ("de", "encrypted", 2)}
APP_ONLY = {"write", "stopped"}

tree = ast.parse(open(sys.argv[1], encoding="utf-8").read())
T = next(ast.literal_eval(n.value) for n in tree.body
         if isinstance(n, ast.Assign) and any(getattr(t, "id", "") == "T" for t in n.targets))
bad, n = [], 0
seen = set()
for line in sys.stdin.read().splitlines():
    lang, kind, one, two = line.split("\t")
    if kind == "rom_kinds":  # the kinds the app titles as a ROM's refusal: gui.py's but "tool"
        n += 1
        want = sorted(k for k in T["en"]["refuse"] if k != "tool")
        if sorted(one.split()) != want:
            bad.append(f"the app's ROM kinds {sorted(one.split())} are not gui.py's {want} (but tool)")
        seen.add(("-", kind))
        continue
    if kind == "rejected_title":  # the refusal screen's title
        n += 1
        if one != T[lang]["rejected_title"]:
            bad.append(f"{lang} rejected_title: app \"{one}\", gui.py \"{T[lang]['rejected_title']}\"")
        seen.add((lang, kind))
        continue
    seen.add((lang, kind))
    if kind in APP_ONLY:
        continue
    want = T[lang]["refuse"].get(kind)
    if want is None:
        bad.append(f"{lang} {kind}: gui.py has no such kind")
        continue
    for i, (got, w) in enumerate(((one, want[0]), (two, want[1])), 1):
        n += 1
        if (lang, kind, i) in EXCEPT:
            continue
        if got != w:
            bad.append(f"{lang} {kind} line {i}: app \"{got}\", gui.py \"{w}\"")
if ("-", "rom_kinds") not in seen:
    bad.append("the app's ROM kinds are missing")
for lang in ("en", "de"):
    if (lang, "rejected_title") not in seen:
        bad.append(f"{lang}: the app's refusal title is missing")
    for kind in T[lang]["refuse"]:
        if kind != "tool" and (lang, kind) not in seen:
            bad.append(f"{lang} {kind}: gui.py's kind has no words in the app")
for b in bad:
    print("FAIL", b)
print(f"IMPORT WORDS: {'PASS' if not bad else 'FAIL'} {n} lines")
sys.exit(1 if bad else 0)
