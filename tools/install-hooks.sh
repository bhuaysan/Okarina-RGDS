#!/bin/sh
# Install the repository's local CI hooks.
#
# Hooks live in .git/hooks and are therefore not versioned, so this script is how
# a checkout gets them. It is deliberately thin: the hooks call the same
# tools/preflight.sh that CI calls, so there is only one definition of green.
#
# Bypass for work in progress with `git commit --no-verify`; the pre-push hook is
# the one that matters, because that is the point where work becomes shared.
set -eu
cd "$(dirname "$0")/.."
H=$(git rev-parse --git-path hooks)
mkdir -p "$H"

cat >"$H/pre-commit" <<'HOOK'
#!/bin/sh
# Fast gate on every commit: no ROM/derived artifacts, fixtures green.
set -eu
cd "$(git rev-parse --show-toplevel)"
sh tools/guard-repo.sh
sh tests/run.sh
HOOK

cat >"$H/pre-push" <<'HOOK'
#!/bin/sh
# Full local CI before anything leaves this machine.
set -eu
cd "$(git rev-parse --show-toplevel)"
exec sh tools/preflight.sh
HOOK

chmod +x "$H/pre-commit" "$H/pre-push"
printf 'installed:\n  %s/pre-commit  guard + fixture tests\n  %s/pre-push    full preflight\n' "$H" "$H"
