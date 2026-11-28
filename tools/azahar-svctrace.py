# Trace the game's svc calls through Azahar's GDB stub (ROADMAP D29 (c), spike S16).
# Start the installed, unmodified Azahar with its stub:
#   flatpak run --user --socket=x11 --env=QT_QPA_PLATFORM=xcb org.azahar_emu.Azahar -g 24689 <rom.cci>
# then: TRACE_SITES=<file of "addr imm" lines> TRACE_OUT=build/oracle/<name>.txt TRACE_LIMIT=<n> \
#   gdb -batch -nx -x tools/azahar-svctrace.py
# The sites are the game's own svc instructions in build/import/code.elf (imm < 0x80). Each entry
# line has svc, gdb thread, r0-r4, lr, site; at SendSyncRequest also the command header at r4 (the
# wrappers seen keep the TLS command buffer there, ASSUMPTION; flips if a wrapper uses another
# register). A ret line after each SendSyncRequest has r0 and the reply header and result.
# Output is game state: build/oracle/, never git.
import gdb, time, os
OUT = os.environ["TRACE_OUT"]; LIMIT = int(os.environ.get("TRACE_LIMIT", "1500"))
sites = [l.split() for l in open(os.environ["TRACE_SITES"])]
f = open(OUT, "w"); n = [0]; t0 = [0.0]
def reg(r): return int(gdb.parse_and_eval("$" + r)) & 0xffffffff
def word(a):
    return int.from_bytes(bytes(gdb.selected_inferior().read_memory(a, 4)), "little")
class Entry(gdb.Breakpoint):
    def __init__(self, addr, imm):
        super().__init__("*0x" + addr, internal=True); self.imm = imm
    def stop(self):
        th = gdb.selected_thread().num
        r = [reg("r%d" % i) for i in range(5)]
        line = "svc 0x%02x th=%d r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x lr=%08x site=%08x" % (
            self.imm, th, *r, reg("lr"), reg("pc"))
        if self.imm == 0x32 and 0x1ff80000 <= r[4] < 0x1ffa0000:
            line += " cmd=%08x" % word(r[4])
        f.write(line + "\n"); n[0] += 1
        return n[0] >= LIMIT
class Return(gdb.Breakpoint):
    def __init__(self, addr):
        super().__init__("*0x%x" % (int(addr, 16) + 4), internal=True)
    def stop(self):
        r0, r4 = reg("r0"), reg("r4")
        line = "ret pc=%08x r0=%08x" % (reg("pc") - 4, r0)
        if 0x1ff80000 <= r4 < 0x1ffa0000:
            line += " reply=%08x res=%08x" % (word(r4), word(r4 + 4))
        f.write(line + "\n")
        return False
gdb.execute("set pagination off"); gdb.execute("set architecture arm")
gdb.execute("target remote 127.0.0.1:24689")
for a, imm in sites:
    Entry(a, int(imm, 16))
    if int(imm, 16) == 0x32: Return(a)
t0[0] = time.time()
try:
    gdb.execute("continue")
except gdb.error as e:
    f.write("# gdb error: %s\n" % e)
f.write("# %d svc entries in %.2f s wall\n" % (n[0], time.time() - t0[0])); f.close()
gdb.execute("detach")
