#!/bin/sh
# Only synthetic data in disposable repositories, including when run by a hook.
set -eu
guard=$PWD/tools/guard-repo.sh
work=$(mktemp -d "$PWD/build/fixtures/guard.XXXXXX")
trap 'rm -rf "$work"' EXIT
unset $(git rev-parse --local-env-vars)
git init -q -b trunk "$work/full"
cd "$work/full"
git config user.name Fixture
git config user.email fixture@example.invalid
git config commit.gpgsign false
commit() { git add -A && git commit -qm "$1"; }
check() {
  expected=$1
  shift
  rc=0
  sh "$guard" "$@" >"$work/log" 2>&1 || rc=$?
  if [ "$rc" != "$expected" ]; then
    cat "$work/log"
    exit 1
  fi
}
contains() { grep -Fq -- "$1" "$work/log" || { cat "$work/log"; echo "missing $1"; exit 1; }; }

mkdir docs
truncate -s 1048577 docs/large
truncate -s 1048576 limit
printf 'synthetic marker' >ordinary
commit allowed
check 0
check 0 --history
contains 'HISTORY GUARD: ok'

git switch -qc side
git mv ordinary 'odd name.ELF'
commit rename
elf=$(git rev-parse 'HEAD:odd name.ELF')
git mv 'odd name.ELF' ordinary
commit restore
git switch -q trunk
check 0 --history  # The side branch is still outside HEAD.
git merge -q --no-ff --no-commit side
printf 'merge only' >merge.apk
commit merge
apk=$(git rev-parse HEAD:merge.apk)
rm merge.apk
git mv docs/large large
printf 'synthetic marker' >"line
break.3ds"
mkdir savefiles
touch savefiles/plain docs/key.pem
commit prohibited
big=$(git rev-parse HEAD:large)
check 1
contains 'break.3ds'
contains 'savefiles/plain'
contains 'docs/key.pem'
contains 'over 1 MiB'
git rm -qr large savefiles docs/key.pem "line
break.3ds"
commit delete
check 0
contains 'GUARD: ok'
check 1 --history
contains "odd name.ELF' $elf"
contains "merge.apk' $apk"
contains "large' $big"
contains 'line\nbreak.3ds'
contains 'savefiles/plain'
contains 'docs/key.pem'
if grep -Fq 'synthetic marker' "$work/log"; then exit 1; fi

git clone -q --depth=1 "file://$work/full" "$work/shallow"
cd "$work/shallow"
check 0
check 2 --history
contains 'shallow checkout'
echo "ok:   repository guard checks historical names, merges, sizes and shallow history"
