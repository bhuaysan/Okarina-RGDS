#!/usr/bin/env python3
"""tools/stop-inventory.py implemented, on synthetic copies of its source files and on the real tree.

  python3 tests/tools/stop-inventory-check.py <work dir>

Writes small synthetic copies of svc_list.inc, ipc_*.cpp, ipc_srv.cpp, pica.cpp and s_*.c under the
work dir, runs the tool with --root on them and compares the TSV line for line; then the cases the
parser must refuse (an unknown make_table() statement, a missing file), then the real tree with
every kind non-empty. STOP_INVENTORY names the tool (default tools/stop-inventory.py), for the revert
experiments. Last line: `STOP INVENTORY CHECK: PASS <n> cases` or FAIL.
"""
import os
import shutil
import subprocess
import sys

TOOL = os.environ.get("STOP_INVENTORY", "tools/stop-inventory.py")

SVC_LIST = """\
// SVC(0x7F, Comment, not_a_line)  a comment is not a line
SVC(0x01, ControlMemory, svc_control_memory)  // partial: commit and free
SVC_TODO(0x02, QueryMemory)
SVC(0x03, ExitProcess, svc_exit_process)  // done
"""

IPC_FS = """\
namespace {
bool helper(uint32_t id) {
  switch (id) {
    case 0x00000001:  // not a command: no switch (cmd[0])
      return true;
  }
}
}  // namespace

void fs_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x08010002:  // Initialize
      break;
    case 0x080c00c2: {  // OpenArchive, lower-case hex
      break;
    }
    case 0x080D0144:    // two labels, one body
    case 0x080E0080: {
      break;
    }
  }
}

void fs_file_request(KObject* file, uint32_t* cmd) {
  if (cmd[0] == 0x08030102) hle_stop("x");
  switch (cmd[0]) {
    case 0x080200C2: {  // Read
      break;
    }
  }
}

void fs_other(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x0BAD0000:  // not inside a *_request function
      break;
  }
}
"""

IPC_SRV = """\
constexpr ServiceEntry kServices[] = {
    {"APT:U", 5, kServiceAptU},
    {"fs:USER", 7, kServiceFsUser},   // a comment after it
};

const char* service_name(uint32_t id) {
  switch (id) {
    case kServiceAptU: return "APT:U";
  }
}

void srv_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010002:  // RegisterClient
      break;
  }
}
"""

PICA = """\
constexpr uint32_t kFinalize = 0x010;
struct Range {
  uint16_t first, last;
};
constexpr Range kTriggers[] = {
    {0x011, 0x012}, {0x063, 0x063},
};

constexpr Table make_table() {
  Table t{};
  for (uint32_t id = 0; id < kNumRegs; ++id) t.h[id] = store;
  for (const Range& r : kTriggers)
    for (uint32_t id = r.first; id <= r.last; ++id) t.h[id] = trigger;
  t.h[kFinalize] = finalize;
  t.h[0x110] = t.h[0x111] = framebuffer_cache;
  for (uint32_t id = 0x233; id <= 0x234; ++id) t.h[id] = fixedattrib_data;
  for (uint32_t id = 0x2C0; id <= 0x2C3; ++id)
    if (id != 0x2C1 && id != 0x2C2) t.h[id] = vsh_transfer;
  t.h[0x012] = store;
  return t;
}
"""

S_FILES = {
    "s_b_second.c": "// expect-stop: Enable a second time\nint main() {}\n",
    "s_a_first.c": "// expect-stop: SendCaptureBufferInfo size 0x10\n",
    "s_c_none.c": "// no expect-stop on the first line\n// expect-stop: not first\n",
    "t_d_pass.c": "// expect-stop: a t_ program is no s_ program\n",
}

WANT = [
    "svc\t0x01\tControlMemory\tdone",
    "svc\t0x02\tQueryMemory\ttodo",
    "svc\t0x03\tExitProcess\tdone",
    "ipc\tfs\t0x08010002",
    "ipc\tfs\t0x080C00C2",
    "ipc\tfs\t0x080D0144",
    "ipc\tfs\t0x080E0080",
    "ipc\tfs-file\t0x080200C2",
    "ipc\tsrv\t0x00010002",
    "service\tAPT:U",
    "service\tfs:USER",
    "pica\t0x010\tfinalize",
    "pica\t0x011\ttrigger",
    "pica\t0x063\ttrigger",
    "pica\t0x110\tframebuffer_cache",
    "pica\t0x111\tframebuffer_cache",
    "pica\t0x233\tfixedattrib_data",
    "pica\t0x234\tfixedattrib_data",
    "pica\t0x2C0\tvsh_transfer",
    "pica\t0x2C3\tvsh_transfer",
    "expect-stop\ts_a_first.c\tSendCaptureBufferInfo size 0x10",
    "expect-stop\ts_b_second.c\tEnable a second time",
]


def write(root, rel, text):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def tree(root):
    shutil.rmtree(root, ignore_errors=True)
    write(root, "runtime/hle/svc_list.inc", SVC_LIST)
    write(root, "runtime/hle/ipc_fs.cpp", IPC_FS)
    write(root, "runtime/hle/ipc_srv.cpp", IPC_SRV)
    write(root, "runtime/pica/pica.cpp", PICA)
    for name, text in S_FILES.items():
        write(root, "tests/guest/" + name, text)


def run(*args):
    p = subprocess.run([sys.executable, TOOL, "implemented", *args], capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr


def main():
    if len(sys.argv) != 2:
        print("usage: stop-inventory-check.py <work dir>")
        return 2
    work = sys.argv[1]
    passed, failed = 0, []

    def case(name, ok, detail=""):
        nonlocal passed
        if ok:
            passed += 1
            print(f"ok:   {name}")
        else:
            failed.append(name)
            print(f"FAIL: {name}{': ' + detail if detail else ''}")

    # 1. The synthetic tree, one case per kind and one for the whole list.
    syn = os.path.join(work, "synthetic")
    tree(syn)
    rc, out, err = run("--root", syn)
    got = out.splitlines()
    case("synthetic tree: exit 0", rc == 0, err.strip())
    for kind in ("svc", "ipc", "service", "pica", "expect-stop"):
        g = [line for line in got if line.split("\t")[0] == kind]
        w = [line for line in WANT if line.split("\t")[0] == kind]
        case(f"synthetic {kind} lines", g == w, f"got {g}, want {w}")
    case("synthetic tree: nothing else printed", got == WANT,
         f"extra {[x for x in got if x not in WANT]}")

    # 2. What it must refuse rather than skip.
    bad = os.path.join(work, "unknown-stmt")
    tree(bad)
    write(bad, "runtime/pica/pica.cpp", PICA.replace("  return t;\n", "  t.h[0x300] = pick(1);\n  return t;\n"))
    rc, out, err = run("--root", bad)
    case("an unknown make_table() statement: exit 1, named", rc == 1 and "pick(1)" in err, f"rc {rc} {err.strip()}")
    bad = os.path.join(work, "unknown-cond")
    tree(bad)
    write(bad, "runtime/pica/pica.cpp", PICA.replace("id != 0x2C2", "id < 0x2C2"))
    rc, out, err = run("--root", bad)
    case("an unknown make_table() condition: exit 1", rc == 1 and "condition" in err, f"rc {rc} {err.strip()}")
    bad = os.path.join(work, "missing")
    tree(bad)
    os.remove(os.path.join(bad, "runtime/hle/ipc_srv.cpp"))
    rc, out, err = run("--root", bad)
    case("a missing ipc_srv.cpp: exit 1, named", rc == 1 and "ipc_srv.cpp" in err and out == "", f"rc {rc} {err.strip()}")
    rc, out, err = run("--root")
    case("--root without a dir: usage, exit 2", rc == 2, f"rc {rc}")

    # 3. The real tree: every kind present, fs and fs-file both found.
    rc, out, err = run()
    got = out.splitlines()
    counts = {k: sum(1 for x in got if x.split("\t")[0] == k)
              for k in ("svc", "ipc", "service", "pica", "expect-stop")}
    case(f"real tree: exit 0, every kind non-zero {counts}", rc == 0 and all(counts.values()), err.strip())
    case("real tree: fs and fs-file commands",
         any(x.startswith("ipc\tfs\t") for x in got) and any(x.startswith("ipc\tfs-file\t") for x in got))

    if failed:
        print(f"STOP INVENTORY CHECK: FAIL {len(failed)} of {passed + len(failed)} cases")
        return 1
    print(f"STOP INVENTORY CHECK: PASS {passed} cases")
    return 0


if __name__ == "__main__":
    sys.exit(main())
