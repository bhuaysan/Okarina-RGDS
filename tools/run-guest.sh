#!/bin/sh
# Run the guest loader on this host, under qemu-arm; the 64-bit guest (tools/build-guest64.sh)
# under qemu-aarch64, by the binary's ELF class.
# Usage: sh tools/run-guest.sh <image.elf> [seconds] [guest-binary] [guest options...]
#        defaults: 30 seconds, build/guest/guest; options (e.g. --romfs <file>:<offset>:<size>)
#        go to the guest after the image, so seconds and guest-binary must be given first.
#        The real program runs its main loop without end: give it --frames <n> (exit 4).
#        GUEST_LEVER=<mask> in the environment appends --lever <mask> to the guest's options
#        (ROADMAP D39, the app's --ei lever): a whole suite runs with a lever on by setting it once.
#        GUEST_SAVE_DIR=<dir> appends --save-dir <dir> when the options name none: suites that run
#        at once do not wait for each other's lock on the default, build/save.
# Exit code: the guest's own (docs/guest-process.md §3: 0 EXIT, 2 refused, 3 STOP, 4 END
# after --frames), or 137 when the time limit killed it.
#
# Two things here are load-bearing:
#   unshare -Urpf   a private pid namespace. The 32-bit C library refuses process ids above
#                   65535, and a desktop hands those out; inside the namespace they start at 1.
#   timeout         as a child of the namespace's first process. As that first process
#                   itself it fails with exit 125, and outside the namespace it cannot kill
#                   the guest - a hanging guest would then hang the caller.
#   --foreground   (round 133) timeout stays in the caller's process group instead of making its own.
#                   A terminal's ^C or hangup is sent to the whole foreground group, so it reaches
#                   qemu-arm too (it ended only pica-live before: the guest lived on). What it
#                   changes for children: on the time limit timeout signals only its direct child
#                   (qemu-arm, one process; its guest threads die with it) and not the group; the
#                   namespace ends with its first process, which takes anything left with it.
# A guest that crashes writes no core file: qemu's would be the game's memory, about 95 MB, in
# the working directory (reviews 102, 105).
set -eu
ulimit -c 0
IMAGE=${1:?usage: run-guest.sh <image.elf> [seconds] [guest-binary]}
SECONDS_LIMIT=${2:-30}
GUEST=${3:-build/guest/guest}
# The default binary is built only by tools/build-guest.sh; preflight does not refresh it.
if [ -z "${3:-}" ] && [ -e "$GUEST" ] &&
   [ -n "$(find runtime -type f -newer "$GUEST" 2>/dev/null | head -n 1)" ]; then
  echo "run-guest: warning: $GUEST is older than runtime/ sources — run sh tools/build-guest.sh" >&2
fi
if [ $# -gt 3 ]; then shift 3; else shift $#; fi
if [ -n "${GUEST_SAVE_DIR:-}" ]; then
  case " $* " in *" --save-dir "*) ;; *) set -- "$@" --save-dir "$GUEST_SAVE_DIR" ;; esac
fi
if [ -n "${GUEST_LEVER:-}" ]; then set -- "$@" --lever "$GUEST_LEVER"; fi
QEMU=qemu-arm
[ "$(od -An -tu1 -j4 -N1 "$GUEST" 2>/dev/null | tr -d ' ')" != 2 ] || QEMU=qemu-aarch64
exec unshare -Urpf --mount-proc sh -c \
  'q=$1 g=$2 i=$3 s=$4; shift 4; timeout --foreground -s KILL "$s" "$q" "$g" "$i" "$@"; exit $?' \
  run-guest "$QEMU" "$GUEST" "$IMAGE" "$SECONDS_LIMIT" "$@"
