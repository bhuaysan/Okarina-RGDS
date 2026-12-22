"""Run a local preflight and its children on a subset of the caller's CPUs."""

import os
import sys

limit = os.environ.get("PREFLIGHT_CPUS") or "4"
if not limit.isascii() or not limit.isdecimal():
    print("FAIL: PREFLIGHT_CPUS must be a non-negative integer", file=sys.stderr)
    sys.exit(2)

count = int(limit)
if count:
    cpus = sorted(os.sched_getaffinity(0))[:count]
    os.sched_setaffinity(0, cpus)
    # Nested preflights (tests/tools) must not lower the priority again.
    priority = os.nice(max(0, 10 - os.nice(0)))
    print(f"preflight: CPUs {','.join(map(str, cpus))}, nice {priority}", flush=True)

    # Split the available CPUs between concurrent fixture areas and their workers.
    areas = max(1, len(cpus) // 2)
    workers = len(cpus) // areas
    os.environ["PREFLIGHT_AREAS"] = str(areas)
    for name in ("APP_JOBS", "GUEST_JOBS"):
        os.environ.setdefault(name, str(workers))

os.execvp(sys.argv[1], sys.argv[1:])
