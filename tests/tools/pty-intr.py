#!/usr/bin/env python3
"""Round 133: tools/run-guest.sh under a pty (what a person at a terminal has).

usage: pty-intr.py <hang.elf> <guest-binary> <case>      (run from the repository root)
  intr    ^C typed at the terminal: the guest process ends within 1 s, run-guest.sh with it
  hangup  the terminal goes away (master closed): the same
  limit   nobody types: the time limit (2 s) still ends a hung guest, exit 137
Prints "PASS <case>" and exits 0, or says what was seen and exits 1. The guest is found by a
marker in its command line (its --save-dir name), so a leftover from another run is not taken.
"""
import os, pty, signal, subprocess, sys, tempfile, time

elf, guest, case = sys.argv[1:4]
marker = "r133-%s-%d" % (case, os.getpid())
save = os.path.join(tempfile.gettempdir(), marker)
os.makedirs(save, exist_ok=True)


def guest_pids():
    out = subprocess.run(["pgrep", "-f", "--", "--save-dir " + save], capture_output=True, text=True).stdout
    return [int(p) for p in out.split() if p.isdigit() and int(p) != os.getpid()]


def qemu_alive():
    for p in guest_pids():
        try:
            with open("/proc/%d/cmdline" % p, "rb") as f:
                if f.read().startswith(b"qemu-arm"):
                    return p
        except OSError:
            pass
    return 0


limit = "2" if case == "limit" else "30"
pid, master = pty.fork()
if pid == 0:
    os.execvp("sh", ["sh", "tools/run-guest.sh", elf, limit, guest, "--save-dir", save])
t0 = time.time()
q = 0
while time.time() - t0 < 10 and not q:
    q = qemu_alive()
    time.sleep(0.05)


def fail(why):
    print("FAIL %s: %s" % (case, why))
    for p in guest_pids():
        try:
            os.kill(p, signal.SIGKILL)
        except OSError:
            pass
    sys.exit(1)


if not q:
    fail("the guest never started")
time.sleep(0.5)  # past the loader's start: ^C must find a running guest
if case == "intr":
    os.write(master, b"\x03")
elif case == "hangup":
    os.close(master)
else:
    os.set_blocking(master, False)
t1 = time.time()
limit_s = 1.0 if case != "limit" else 6.0
status = None
while time.time() - t1 < limit_s + 0.5:
    if case == "intr":
        os.set_blocking(master, False)
        try:
            os.read(master, 4096)  # keep the pty's buffer empty
        except OSError:
            pass
    r, st = os.waitpid(pid, os.WNOHANG)
    if r:
        status = st
        break
    time.sleep(0.02)
took = time.time() - t1
if status is None:
    fail("run-guest.sh still running %.1f s after the trigger" % took)
if qemu_alive():
    fail("the guest is still alive after run-guest.sh ended")
code = os.waitstatus_to_exitcode(status)
if case == "limit":
    if code != 137:
        fail("the time limit ended the run with exit %d, want 137" % code)
elif took > 1.0:
    fail("the guest took %.2f s to end after the %s" % (took, case))
print("PASS %s (%.2f s, exit %d)" % (case, took, code))
