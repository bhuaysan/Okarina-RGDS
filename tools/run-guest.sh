#!/bin/sh
# Run the guest loader on this host, under qemu-arm.
# Usage: sh tools/run-guest.sh <image.elf> [seconds] [guest-binary]
#        defaults: 30 seconds, build/guest/guest
# Exit code: the guest's own (docs/guest-process.md §3), or 137 when the time limit killed it.
#
# Two things here are load-bearing:
#   unshare -Urpf   a private pid namespace. The 32-bit C library refuses process ids above
#                   65535, and a desktop hands those out; inside the namespace they start at 1.
#   timeout         as a child of the namespace's first process. As that first process
#                   itself it fails with exit 125, and outside the namespace it cannot kill
#                   the guest - a hanging guest would then hang the caller.
set -eu
IMAGE=${1:?usage: run-guest.sh <image.elf> [seconds] [guest-binary]}
SECONDS_LIMIT=${2:-30}
GUEST=${3:-build/guest/guest}
# The default binary is built only by tools/build-guest.sh; preflight does not refresh it.
if [ -z "${3:-}" ] && [ -e "$GUEST" ] &&
   [ -n "$(find runtime -type f -newer "$GUEST" 2>/dev/null | head -n 1)" ]; then
  echo "run-guest: warning: $GUEST is older than runtime/ sources — run sh tools/build-guest.sh" >&2
fi
exec unshare -Urpf --mount-proc sh -c \
  'timeout -s KILL "$3" qemu-arm "$1" "$2"; exit $?' run-guest "$GUEST" "$IMAGE" "$SECONDS_LIMIT"
