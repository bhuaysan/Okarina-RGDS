#!/bin/sh
# Starts the task loop (tools/loop/loop.py run) for one package in its own tmux session.
#
# Usage: sh tools/loop/start.sh <package dir>      e.g. runs/loop/stops-1
# The session is named oot-loop-<package name>; attach with `tmux attach -t <name>`, stop after the
# running task with `touch <package>/STOP`, look in with `python3 tools/loop/loop.py status <pkg>`.
# tmux, not nohup: preflight's SIGHUP timing cases fail under an ignored SIGHUP (tools/preflight.sh).
# The pane stays open after the loop ends, so its last lines can be read.
set -eu
[ "$#" -eq 1 ] || { echo "usage: sh tools/loop/start.sh <package dir>"; exit 2; }
command -v tmux >/dev/null || { echo "start: tmux is not installed"; exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
pkg=$(cd "$1" && pwd)
python3 "$repo/tools/loop/loop.py" check "$pkg" || exit 2
name="oot-loop-$(basename "$pkg" | tr -c 'A-Za-z0-9_\n-' '-')"
if tmux has-session -t "=$name" 2>/dev/null; then
  echo "start: tmux session $name is already running (tmux attach -t $name)"; exit 1
fi
tmux new-session -d -s "$name" -c "$repo" \
  "python3 tools/loop/loop.py run '$pkg'; echo; echo 'loop ended (exit '\$?'); Enter closes'; read x"
echo "start: loop running in tmux session $name — tmux attach -t $name"
