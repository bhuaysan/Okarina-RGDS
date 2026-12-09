"""ROADMAP item 160 (D61), the callers of app/src/dev/okarina/app/SharedFolder.java: the game and
the builder settle the shared folder (old OoT3D-Native/ renamed once to Okarina-RGDS/) before
anything of theirs touches or makes Okarina-RGDS/, and a refusal stops them.

SharedFolderTest checks the rule itself; this checks that it is applied, in the order that keeps
the update from refusing itself: Main.sharedSaveDir() makes Okarina-RGDS/saves (mkdirs) and
importedRomfs()/showImport() read and make the ROM folder, so a settle after them would find
both names on every update (BOTH), and a settle whose refusal is ignored would start a run on an
empty new folder while the saves stay under the old name.

Checked (text of the sources, no Android build):
  Main.startRun: each sharedSaveDir()/importedRomfs()/showImport() call comes after
    `if (!settleFolder()) return;`, which comes after the last storage check before the call;
  Main.settleFolder: SharedFolder.settle and .refusal, refuse(why), `return false` on a refusal;
  BuilderScreen.env: SharedFolder.settle before folder().list(), the list only without a refusal,
    the refusal handed to Flow.Env.

Usage: python3 tests/app/check-shared-folder-order.py [<Main.java> <BuilderScreen.java>]
Last line "SHARED FOLDER ORDER: PASS" or "SHARED FOLDER ORDER: FAIL <n>"."""
import re
import sys

args = sys.argv[1:] or ["app/src/dev/okarina/app/Main.java",
                        "builder-apk/app/src/dev/okarina/app/BuilderScreen.java"]
failures = 0


def fail(what):
    global failures
    print("FAIL " + what)
    failures += 1


def body(text, head, name):
    """The braces-balanced body of the first method whose declaration contains head."""
    at = text.find(head)
    if at < 0:
        fail("no %s" % name)
        return ""
    start = text.find("{", at)
    depth = 0
    for k in range(start, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[start:k + 1]
    fail("%s is not closed" % name)
    return ""


def code_only(s):
    """Comments removed, so a call named in a comment counts for nothing."""
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


main = code_only(open(args[0], encoding="utf-8").read())
builder = code_only(open(args[1], encoding="utf-8").read())

run = body(main, "private void startRun()", "Main.startRun")
SETTLE = "if (!settleFolder()) return;"
calls = [m.start() for m in re.finditer(r"\b(?:sharedSaveDir|importedRomfs|showImport)\(\)", run)]
if not calls:
    fail("Main.startRun calls none of sharedSaveDir/importedRomfs/showImport")
for p in calls:
    gate = max(run.rfind("hasStorage()", 0, p), 0)
    s = run.rfind(SETTLE, 0, p)
    if s < gate:
        line = run.count("\n", 0, p) + 1
        fail("Main.startRun line %d: %s without `%s` after the storage check before it"
             % (line, run[p:run.find("(", p)], SETTLE))
if run.count("settleFolder()") != run.count(SETTLE):
    fail("Main.startRun calls settleFolder() without returning on its refusal")

settle = body(main, "private boolean settleFolder()", "Main.settleFolder")
for need in ("SharedFolder.settle(", "SharedFolder.refusal(", "if (why == null) return true;",
             "refuse(why);", "return false;"):
    if need not in settle:
        fail("Main.settleFolder lacks `%s`" % need)
if settle and settle.find("refuse(why);") > settle.find("return false;"):
    fail("Main.settleFolder returns before it refuses")

env = body(builder, "private Flow.Env env()", "BuilderScreen.env")
s, lst = env.find("SharedFolder.settle("), env.find("folder().list()")
if s < 0 or lst < 0 or s > lst:
    fail("BuilderScreen.env: SharedFolder.settle does not come before folder().list()")
if not re.search(r"refusal\s*==\s*null\s*\?\s*folder\(\)\.list\(\)", env):
    fail("BuilderScreen.env lists the dumps also with a folder refusal")
if not re.search(r"new Flow\.Env\([^;]*\brefusal\)", env):
    fail("BuilderScreen.env does not hand the refusal to Flow.Env")

print("SHARED FOLDER ORDER: PASS" if failures == 0 else "SHARED FOLDER ORDER: FAIL %d" % failures)
sys.exit(1 if failures else 0)
