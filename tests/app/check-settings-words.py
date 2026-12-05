"""The settings screen's words (SettingsText.java) against the builder window's
(builder/oot3d_builder/gui.py, T[lang][key]), ROADMAP item 144 slice 4: the same setting has the
same name and help line in English and German. Reads SettingsTextTest's dump on stdin; gui.py is
parsed, not imported. Prints "SETTINGS WORDS: PASS <n> words" or each difference."""
import ast
import sys

tree = ast.parse(open(sys.argv[1], encoding="utf-8").read())
T = next(ast.literal_eval(n.value) for n in tree.body
         if isinstance(n, ast.Assign) and any(getattr(t, "id", "") == "T" for t in n.targets))
bad, n = [], 0
for line in sys.stdin.read().splitlines():
    lang, key, text = line.split("\t")
    n += 1
    want = T[lang].get(key)
    if want != text:
        bad.append(f"{lang} {key}: app \"{text}\", gui.py \"{want}\"")
for b in bad:
    print("FAIL", b)
print(f"SETTINGS WORDS: {'PASS' if not bad and n else 'FAIL'} {n} words")
sys.exit(1 if bad or not n else 0)
