#!/usr/bin/env python3
"""The device hook refuses what it says it refuses, and .claude/settings.json runs it.

.claude/hooks/device-guard.py holds the device rules of AGENTS.md §1 for adb and fastboot
commands. A hook nobody runs is decoration, so this check runs the script the way Claude Code does
(the event as JSON on stdin, exit 2 = refused) and reads the settings file for the wiring.
"""
import json
import os
import subprocess
import sys

HOOK = ".claude/hooks/device-guard.py"

settings = json.load(open(".claude/settings.json", encoding="utf-8"))
wired = [h for entry in settings["hooks"]["PreToolUse"]
         if "Bash" in entry.get("matcher", "").split("|")
         for h in entry["hooks"] if HOOK in h.get("command", "")]
assert wired, f".claude/settings.json does not run {HOOK} for Bash"

ADB = os.path.expanduser("~/Tools/android-sdk/platform-tools/adb")
D = "/data/local/tmp/oot3ds"
REFUSED, PASSES = 2, 0
cases = [
    # never rm -rf: the incident of 2026-12-06 and its spellings
    (REFUSED, f'"{ADB}" shell run-as dev.okarina.app rm -rf files/x'),
    (REFUSED, f'{ADB} shell "rm -r {D}/old"'),
    (REFUSED, f'{ADB} shell rm -f -R {D}/old'),
    (REFUSED, f'A="{ADB}"; "$A" shell "cd {D} && rm -rf run1"'),
    (REFUSED, f'timeout 30 {ADB} -s XYZ shell rm --recursive {D}/x'),
    # never pm clear, never the owner's player app, never the owner's shared folder
    (REFUSED, f'{ADB} shell pm clear dev.okarina.app'),
    (REFUSED, f'{ADB} uninstall dev.okarina.game'),
    (REFUSED, f'{ADB} shell pm uninstall --user 0 dev.okarina.game'),
    (REFUSED, f'{ADB} uninstall dev.oot3dnative.game'),  # the player app under its name before D61
    (REFUSED, f'{ADB} shell rm /storage/emulated/0/OoT3D-Native/saves/savedata/save00.bin'),
    (REFUSED, f'{ADB} shell "rm /sdcard/OoT3D-Native/states/quick/a"'),
    (REFUSED, f'{ADB} shell rm /storage/emulated/0/Okarina-RGDS/saves/savedata/save00.bin'),
    (REFUSED, f'{ADB} shell "rm /sdcard/Okarina-RGDS/game.cci"'),
    (PASSES, f'{ADB} shell ls /storage/emulated/0/Okarina-RGDS/saves'),
    # never flash, never the system partition
    (REFUSED, 'fastboot flash boot boot.img'),
    (REFUSED, f'{ADB} reboot bootloader'),
    (REFUSED, f'{ADB} remount'),
    (REFUSED, f'{ADB} shell mount -o rw,remount /system'),
    (REFUSED, f'{ADB} shell dd if=/x of=/dev/block/by-name/boot'),
    # push only into /data/local/tmp/oot3ds/
    (REFUSED, f'{ADB} push guest /sdcard/guest'),
    (REFUSED, f'{ADB} push guest {D}/../guest'),
    (REFUSED, f'D=/data/local/tmp; {ADB} push guest $D/guest'),
    # what the device brief does passes
    (PASSES, f'D={D}; {ADB} push build/stage $D/run7'),
    (PASSES, f'{ADB} push "build/stage" "{D}/run 8"'),
    (PASSES, f'{ADB} shell "chmod 755 {D}/run7/guest && sh {D}/run7/runall.sh"'),
    (PASSES, f'{ADB} shell rm {D}/run7/real-1.txt'),
    (PASSES, f'{ADB} install -r build/app/oot3d.apk'),
    (PASSES, f'{ADB} install -r build/game/oot3d-game.apk'),
    (PASSES, f'{ADB} uninstall dev.okarina.app'),
    (PASSES, f'{ADB} shell am force-stop com.cghs.stresstest'),
    (PASSES, f'{ADB} shell run-as dev.okarina.app mkdir -m 700 files/x'),
    (PASSES, f'{ADB} logcat -d -s OOT3D | grep -a "rm -rf"'),
    (PASSES, f'{ADB} push guest $UNSET_HERE/guest'),
    # text that only mentions adb is not an adb command
    (PASSES, 'git commit -m "never adb shell rm -rf, never pm clear"'),
    (PASSES, "cat <<'EOF'\nadb shell rm -rf /data\nEOF"),
    (PASSES, 'grep -n "fastboot" AGENTS.md'),
    (PASSES, 'rm -rf build/scratch'),
]

failed = []
for want, command in cases:
    event = {"tool_name": "Bash", "tool_input": {"command": command}}
    r = subprocess.run([sys.executable, HOOK], input=json.dumps(event), capture_output=True, text=True)
    if r.returncode != want:
        failed.append(f"  want {want} got {r.returncode}: {command!r} {r.stderr.strip()}")
# other tools pass untouched
r = subprocess.run([sys.executable, HOOK], input=json.dumps({"tool_name": "Read", "tool_input": {"file_path": "x"}}),
                   capture_output=True, text=True)
if r.returncode != PASSES:
    failed.append("  a Read call is refused")

if failed:
    print("\n".join(failed))
    sys.exit(1)
print(f"{len(cases) + 1} cases as expected")
