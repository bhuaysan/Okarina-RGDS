#!/bin/sh
# Default to the fast working-tree check. Full preflight also runs --history.
exec python3 "$(dirname "$0")/guard-repo.py" "$@"
