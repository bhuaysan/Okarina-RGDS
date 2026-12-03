#!/usr/bin/env python3
"""tools/stop-sweep.py static, on synthetic objdump text and a synthetic inventory tree.

  python3 tests/tools/stop-sweep-check.py <work dir>

Writes an objdump-shaped text (llvm-objdump -d --triple=armv6k layout, invented instructions) and a
small svc_list.inc / ipc_*.cpp under the work dir, runs the tool with --objdump-text and --root and
compares the TSV line for line: an svc gap (todo and missing), an svc above 0xFF dropped, an unused
todo, ipc headers via movw/movt, via a literal and via `add rZ, <TLS>, #0x80`, a store at another
offset, a constant forgotten by a call or a new function, a known header. Then the refusals (a
missing inventory file, bad usage) and, when build/import/code.elf exists, the real ELF's summary.
STOP_SWEEP names the tool (default tools/stop-sweep.py), for the revert experiments. Last line:
`STOP SWEEP CHECK: PASS <n> cases` or FAIL.
"""
import os
import re
import shutil
import subprocess
import sys

TOOL = os.environ.get("STOP_SWEEP", "tools/stop-sweep.py")

SVC_LIST = """\
SVC(0x01, ControlMemory, svc_control_memory)  // done
SVC_TODO(0x02, QueryMemory)
SVC_TODO(0x35, GetProcessId)
SVC_TODO(0x3C, Break)
"""

IPC_SRV = """\
void srv_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010002:  // RegisterClient
      break;
    case 0x00050100:
      break;
  }
}
"""

T = "\t"
OBJDUMP = f"""
code.elf:\tfile format elf32-littlearm

Disassembly of section .text:

00100000 <sub_00100000>:
  100000: ef000001     {T}svc{T}#0x1
  100004: ef000035     {T}svc{T}#0x35
  100008: ef000035     {T}svc{T}#0x35
  10000c: ef00003c     {T}svc{T}#0x3c
  100010: ef000077     {T}svc{T}#0x77
  100014: ef14e1a0     {T}svc{T}#0x14e1a0
  100018: 0f000002     {T}svceq{T}#0x2
  10001c: e12fff1e     {T}bx{T}lr

00100020 <sub_00100020>:
  100020: ee1d0f70     {T}mrc{T}p15, #0x0, r0, c13, c0, #0x3
  100024: e3001234     {T}movw{T}r1, #0x1234
  100028: e3401abc     {T}movt{T}r1, #0xabc
  10002c: e5801080     {T}str{T}r1, [r0, #0x80]
  100030: e59f2010     {T}ldr{T}r2, [pc, #0x10]         @ 0x100048 <sub_00100020+0x28>
  100034: e5802080     {T}str{T}r2, [r0, #0x80]
  100038: e3a03802     {T}mov{T}r3, #131072
  10003c: e5803084     {T}str{T}r3, [r0, #0x84]
  100040: e5803000     {T}str{T}r3, [r0]
  100044: e12fff1e     {T}bx{T}lr
  100048: 00050100     {T}andeq{T}r0, r5, r0, lsl #2

0010004c <sub_0010004c>:
  10004c: e5801080     {T}str{T}r1, [r0, #0x80]
  100050: ee1d5f70     {T}mrc{T}p15, #0x0, r5, c13, c0, #0x3
  100054: e2854080     {T}add{T}r4, r5, #128
  100058: e59f0018     {T}ldr{T}r0, [pc, #0x18]         @ 0x100078 <sub_0010004c+0x2c>
  10005c: e5840000     {T}str{T}r0, [r4]
  100060: e3a06802     {T}mov{T}r6, #131072
  100064: e5846004     {T}str{T}r6, [r4, #0x4]
  100068: e3a01806     {T}mov{T}r1, #393216
  10006c: ebffffff     {T}bl{T}0x100070 <sub_0010004c+0x24>
  100070: e5841000     {T}str{T}r1, [r4]
  100074: e5856080     {T}str{T}r6, [r5, #0x80]
  100078: 00010002     {T}andeq{T}r0, r1, r2
"""

WANT = """\
gap\tsvc\t0x35\tGetProcessId\t2\t0x00100004
gap\tsvc\t0x3C\tBreak\t1\t0x0010000c
gap\tsvc\t0x77\t?\t1\t0x00100010
unused\tsvc\t0x02\tQueryMemory
known\tipc\t0x00010002\t1\t0x0010005c
gap\tipc\t0x00020000\t1\t0x00100074
known\tipc\t0x00050100\t1\t0x00100034
gap\tipc\t0x0ABC1234\t1\t0x0010002c
summary\tsvc 4 3 1 dropped 1\tipc 4 2 heuristic
"""


def run(args):
    r = subprocess.run([sys.executable, TOOL] + args, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def main(work):
    shutil.rmtree(work, ignore_errors=True)
    root = os.path.join(work, "tree")
    os.makedirs(os.path.join(root, "runtime/hle"))
    with open(os.path.join(root, "runtime/hle/svc_list.inc"), "w") as f:
        f.write(SVC_LIST)
    with open(os.path.join(root, "runtime/hle/ipc_srv.cpp"), "w") as f:
        f.write(IPC_SRV)
    text = os.path.join(work, "objdump.txt")
    with open(text, "w") as f:
        f.write(OBJDUMP)

    fails, cases = [], 0

    def check(name, ok, detail=""):
        nonlocal cases
        cases += 1
        if not ok:
            fails.append(f"{name}: {detail}")

    code, out, err = run(["static", "--objdump-text", text, "--root", root])
    check("synthetic run exits 0", code == 0, f"exit {code}: {err.strip()}")
    got, want = out.splitlines(), WANT.splitlines()
    for i in range(max(len(got), len(want))):
        g = got[i] if i < len(got) else "<none>"
        w = want[i] if i < len(want) else "<none>"
        check(f"line {i + 1}", g == w, f"got [{g}], want [{w}]")

    os.remove(os.path.join(root, "runtime/hle/svc_list.inc"))
    code, out, err = run(["static", "--objdump-text", text, "--root", root])
    check("missing svc_list.inc refused", code == 1 and "svc_list.inc: missing" in err,
          f"exit {code}: {err.strip()}")
    code, _, _ = run(["static"])
    check("no input is a usage error", code == 2, f"exit {code}")
    code, _, _ = run(["static", "x.elf", "--objdump-text", text])
    check("ELF and text together is a usage error", code == 2, f"exit {code}")

    elf = "build/import/code.elf"
    if os.path.isfile(elf):
        code, out, err = run(["static", elf])
        last = out.splitlines()[-1] if out else ""
        m = re.fullmatch(r"summary\tsvc (\d+) \d+ \d+ dropped \d+\tipc (\d+) \d+ heuristic", last)
        check("real ELF summary", code == 0 and m and int(m.group(1)) > 0 and int(m.group(2)) > 0,
              f"exit {code}: [{last}] {err.strip()[:200]}")
        if m:
            print(f"real: {last}")

    for f in fails:
        print("FAIL:", f)
    if fails:
        print(f"STOP SWEEP CHECK: FAIL {len(fails)} of {cases} cases")
        return 1
    print(f"STOP SWEEP CHECK: PASS {cases} cases")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: stop-sweep-check.py <work dir>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
