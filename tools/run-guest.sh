#!/bin/sh
# Run the guest loader on this host, under qemu-arm.
# Usage: sh tools/run-guest.sh <image.elf> [seconds] [guest-binary] [guest options...]
#        defaults: 30 seconds, build/guest/guest; options (e.g. --romfs <file>:<offset>:<size>)
#        go to the guest after the image, so seconds and guest-binary must be given first.
#        The real program runs its main loop without end: give it --frames <n> (exit 4).
# Exit code: the guest's own (docs/guest-process.md §3: 0 EXIT, 2 refused, 3 STOP, 4 END
# after --frames), or 137 when the time limit killed it.
#
# Two things here are load-bearing:
#   unshare -Urpf   a private pid namespace. The 32-bit C library refuses process ids above
#                   65535, and a desktop hands those out; inside the namespace they start at 1.
#   timeout         as a child of the namespace's first process. As that first process
#                   itself it fails with exit 125, and outside the namespace it cannot kill
#                   the guest - a hanging guest would then hang the caller.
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
exec unshare -Urpf --mount-proc sh -c \
  'g=$1 i=$2 s=$3; shift 3; timeout -s KILL "$s" qemu-arm "$g" "$i" "$@"; exit $?' \
  run-guest "$GUEST" "$IMAGE" "$SECONDS_LIMIT" "$@"
