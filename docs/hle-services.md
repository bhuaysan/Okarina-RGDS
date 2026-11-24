# HLE service status

Owner: `hle-kernel`. Update on every change; CI greps this file for `unknown`
rows in services the current milestone needs.

Status legend: `unknown` (never observed) | `stubbed` (returns a default) |
`partial` (main path works) | `done` (exercised by a milestone demo).

| Service / SVC | Status | Since | Evidence |
| --- | --- | --- | --- |
| `svc` memory (control/query) | unknown | — | — |
| `svc` threads, mutex, event, semaphore | unknown | — | — |
| `svc` arbitration, timers, cache no-ops | unknown | — | — |
| `srv:` service manager | unknown | — | — |
| `fs:USER` (RomFS + saves) | unknown | — | — |
| `hid:USER` | unknown | — | — |
| `gsp::Gpu` (framebuffers, cmds, vblank) | unknown | — | — |
| `apt` / `apt:u` (lifecycle, lid) | unknown | — | — |
| `cfg:u` | unknown | — | — |
| `ptm:u` / `ptm:s` | unknown | — | — |
| `ndm:u` | unknown | — | — |
| `ndsp` / `dsp::DSP` (audio, risk R4) | unknown | — | — |
| `y2r:u` | unknown | — | — |
| `mic:u` / `ir:u` / `cam:u` | unknown | — | — |
| `soc:U` / `ssl:C` | unknown | — | — |
| `cecd:u` / `boss:U` / `news:u` / `ac:u` | unknown | — | — |
| `am:net` / `am:u` (title/save data) | unknown | — | — |
