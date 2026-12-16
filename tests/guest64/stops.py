#!/usr/bin/env python3
"""What the 64-bit guest's translator (runtime/guest64/jit.cpp) does not know must end the run by
name, not go on: one tiny program per case, its exit code 3 and its line. And only when the program
gets there: data behind a block's last exit is no STOP (GOES_ON; the game has it at 0x003D9A78).
Usage: stops.py <64-bit guest> <work dir>      Prints "STOPS: PASS <n>" or each failure."""
import os
import struct
import subprocess
import sys

CASES = [
    ("FPSCR vectors", [0xE3A00801, 0xEEE10A10], "FPSCR with vectors or traps"),  # mov r0, #0x10000; vmsr
    ("FPSCR traps", [0xE3A00C01, 0xEEE10A10], "FPSCR with vectors or traps"),    # mov r0, #0x100; vmsr
    ("swp", [0xE1010092], "SWP"),
    ("msr cpsr_f, #imm", [0xE328F20F], "MSR immediate"),
    ("qadd", [0xE1010052], "misc"),
    ("bx to Thumb", [0xE3A00001, 0xE12FFF10], "Thumb code"),
    ("blx to Thumb", [0xFA000000], "BLX to Thumb"),
    ("a branch out of the code", [0xE3A00000, 0xE12FFF10], "branch outside the code"),
    ("smlald", [0xE7410312], "media"),
    ("umulls", [0xE0910392], "long multiply with S"),
    ("d16", [0xEE700B00], "d16-d31"),
    ("vmov.f64 to d16", [0xEEF00B40], "d16-d31"),
    ("vldm decrement after", [0xEC310A02], "vldm form"),
    ("vmov of two registers without its bit 22", [0xEC043B10], "coprocessor transfer"),
    ("mul with a fourth register", [0xE0035393], "multiply"),
    ("msr cpsr_x", [0xE12AF000], "MSR control"),
    ("an unknown word after known ones", [0xE3A00000, 0xE1A00000, 0xE1010092], "SWP"),
]
GOES_ON = [
    ("the game's FPSCR", [0xE3A00403, 0xEEE10A10, 0xEF000003]),
    ("data after two exits with opposite conditions",  # cmp r0, r0; beq +2; bne +1; data; svc 3
     [0xE1500000, 0x0A000001, 0x1A000000, 0x3C751AA5, 0xEF000003]),
    ("data after ExitProcess", [0xEF000003, 0xFFFFFFFF]),
    ("ExitProcess as the code's last word", [0xE1A00000] * 1023 + [0xEF000003]),
]


def elf(path, words):
    code = b"".join(struct.pack("<I", w) for w in words)
    head = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack(
        "<HHIIIIIHHHHHH", 2, 40, 1, 0x100000, 52, 0, 0x05000000, 52, 32, 2, 40, 0, 0)
    load = struct.pack("<8I", 1, 0x1000, 0x100000, 0x100000, len(code), 0x100000, 7, 0x1000)
    stack = struct.pack("<8I", 0x6474E551, 0, 0, 0, 0, 0x4000, 6, 16)
    with open(path, "wb") as f:
        f.write((head + load + stack).ljust(0x1000, b"\0") + code)


def main():
    guest, work = sys.argv[1:3]
    os.makedirs(work, exist_ok=True)
    bad = 0
    for name, words, want in [(n, w + [0xEF000003], s) for n, w, s in CASES] + [(n, w, None) for n, w in GOES_ON]:
        p = os.path.join(work, "stop.elf")
        elf(p, words)
        r = subprocess.run(["sh", "tools/run-guest.sh", p, "20", guest, "--save-dir", os.path.join(work, "sd")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        text = r.stdout.decode("latin-1")
        ok = r.returncode == 0 if want is None else (
            r.returncode == 3 and "guest: STOP jit: " + want in text)
        if not ok:
            bad += 1
            print(f"FAIL: {name}: exit {r.returncode}, want {want!r}: {text[-300:]}")
    if not bad:
        print(f"STOPS: PASS {len(CASES)}, {len(GOES_ON)} go on")
    return 1 if bad else 0


sys.exit(main())
