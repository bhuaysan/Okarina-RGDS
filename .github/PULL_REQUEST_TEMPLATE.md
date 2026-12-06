## What and why

<!-- One paragraph. What changes, and what problem it solves. -->

Milestone: refs M<0-6>

## Evidence

<!-- Commands you ran and their output. "It works" is not evidence. -->

```
```

Perf row added to `docs/perf.md`? yes / no / n-a

## Checklist

- [ ] No game data, extracted assets, generated game code or shader dumps added
      (guard passes locally: `sh tools/guard-repo.sh`)
- [ ] No other 3DS recompilation/decompilation project was used as a source
      (AGENTS.md §1) — documentation references only: <!-- list them -->
- [ ] For any service touched: `docs/hle-services.md` updated, and the status line at its handler
      (`python3 tools/hle-status.py`)
- [ ] Correctness verified by a test or an on-device run, described above
- [ ] A seam (AGENTS.md "Roles and terms")? `Claims:` in its commit, the falsifier's verdict in the
      merge commit; for `runtime/pica/**` that check includes performance (AGENTS.md §5)
- [ ] No `-ffast-math`, no exceptions/RTTI in `runtime/`, no raw guest pointers

## Risk

<!-- What could break, what is still unverified, what you deliberately left out. -->
