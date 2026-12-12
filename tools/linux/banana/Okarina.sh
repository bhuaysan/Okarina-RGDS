# Okarina for BananaOS (ROADMAP item 167, D65): the one file the player copies into
# /data/roms/3ds beside the dump. The "Nintendo 3DS" shelf lists it as "Okarina"; BananaOS's
# run-3ds starts a .sh it cannot read as a Pocket Native launcher with bash, cwd /, the menu's
# environment, its output only in /data/banana/logs/banana-ui.log (RG DS Plus, BananaOS 0.7.0).
# This text is the head of the file; tools/linux/package.sh fills in VERSION, SUM and SKIP and
# appends the programs as a gzip'd tar (BananaOS's busybox tar -z unpacks it: 5.3 MB in 0.44 s
# on the Plus's /data). No game data is in it.
#
# What a start does:
#   - The programs (FILES, below) in /data/okarina are this file's version (VERSION there says
#     so, written last): nothing is unpacked. Otherwise the payload's checksum is checked, it is
#     unpacked into /data/okarina/.okarina-part, and the files are renamed into /data/okarina:
#     first the old VERSION and pick.sh go (the old set is no longer one: the shelf's pick finds
#     no pick.sh and starts nothing of it), then the new programs, pick.sh, VERSION last. An
#     interrupted start leaves no VERSION, so the next start unpacks again; a set without
#     pick.sh is never started by the shelf. Only FILES, VERSION, .okarina-part and round 317's
#     two shelf scripts are ever written or removed here: /data/okarina/<build>/ (saves, imports,
#     shader caches), logs/ and everything else stay as they are. An older Okarina.sh started
#     after a newer one installs its older programs the same way (the version differs); the saves
#     and caches stay.
#   - install.sh puts Okarina on the shelf ([3ds]'s pick and ext in systems.conf, round 317's
#     rule); then the result is shown on the panels (okarina-linux --message) and, when
#     systems.conf changed, the menu is restarted (round 317: banana-ui ended 2 s later,
#     detached; init respawns it and systems-merge reads the file again).
#   - Started again with this version installed: the panels ask "A: back to the menu, Y:
#     uninstall". Y runs install.sh --uninstall, removes FILES and VERSION (saves and caches
#     stay) and restarts the menu; starting Okarina again installs it again.
# Every outcome is one line in /data/okarina/logs/install.log.
# OKARINA_DIR, OKARINA_CONF and OKARINA_SAY (a stand-in for okarina-linux --message) are for
# tests/app/check-banana.sh only.
O=${OKARINA_DIR:-/data/okarina}
CONF=${OKARINA_CONF:-/data/banana/systems.conf}
VERSION='@VERSION@'
SUM=@SUM@
SKIP=@SKIP@
FILES="okarina-linux okarina-import libguest.so run.sh pick.sh install.sh README.txt"
self=$0
case "$SKIP" in
  '' | *[!0-9]*) echo "Okarina.sh: this is the template; tools/linux/package.sh makes the file"; exit 2 ;;
esac
mkdir -p "$O/logs" 2>/dev/null
log() {
  echo "Okarina.sh: $*"
  echo "$(date '+%Y-%m-%d %H:%M:%S') Okarina.sh $VERSION: $*" >>"$O/logs/install.log" 2>/dev/null
}
# say TEXT [KEYS]: TEXT on the panels until one of KEYS (default a; the home key always) is
# pressed; prints the key's name, "none" when nothing can show it or the time ran out.
say() {
  p=${OKARINA_SAY:-$O/okarina-linux}
  if [ -f "$p" ]; then
    k=$("$p" --message "$1" --message-keys "${2:-a}" 2>>"$O/logs/install.log" | sed -n 's/^key=//p')
    echo "${k:-none}"
  else
    echo none
  fi
}
restart_menu() {
  setsid sh -c 'sleep 2; kill $(pidof banana-ui) 2>/dev/null' </dev/null >/dev/null 2>&1 &
}
complete() {
  [ "$(cat "$O/VERSION" 2>/dev/null)" = "$VERSION" ] || return 1
  for f in $FILES; do [ -f "$O/$f" ] || return 1; done
}
payload() { tail -c +$((SKIP + 1)) "$self"; }
unpack() {
  part=$O/.okarina-part
  got=$(payload | sha256sum | cut -d ' ' -f 1)
  if [ "$got" != "$SUM" ]; then
    log "not installed: this Okarina.sh is damaged or cut short (copy it again)"
    say "This Okarina.sh is damaged or was not copied whole.

Copy Okarina.sh into roms/3ds again and start it once more." >/dev/null
    return 1
  fi
  rm -rf "$part" && mkdir -p "$part" || { log "not installed: $part cannot be made"; return 1; }
  if ! payload | tar -xzf - -C "$part" 2>/dev/null; then
    rm -rf "$part"
    log "not installed: the programs cannot be unpacked into $O (is the card full?)"
    say "Okarina could not be unpacked into $O.

Is the card full? Free some space and start Okarina again." >/dev/null
    return 1
  fi
  for f in $FILES VERSION; do
    [ -f "$part/$f" ] || { rm -rf "$part"; log "not installed: $f missing from the file"; return 1; }
  done
  [ "$(cat "$part/VERSION")" = "$VERSION" ] || { rm -rf "$part"; log "not installed: the file's version does not match"; return 1; }
  sync
  rm -f "$O/VERSION" "$O/pick.sh" && sync || { log "not installed: $O/pick.sh cannot be replaced"; return 1; }
  for f in $FILES; do
    [ "$f" = pick.sh ] && continue
    mv -f "$part/$f" "$O/$f" || { log "not installed: $O/$f cannot be replaced"; return 1; }
  done
  sync
  mv -f "$part/pick.sh" "$O/pick.sh" && sync && mv -f "$part/VERSION" "$O/VERSION" && sync ||
    { log "not installed: $O/VERSION cannot be written"; return 1; }
  rm -rf "$part"
  # Round 317's shelf scripts in the folder are replaced by this file.
  rm -f "$O/Install Okarina.sh" "$O/Uninstall Okarina.sh"
  return 0
}
sums() { cksum "$CONF" "$CONF.okarina-state" 2>/dev/null; }
# The games beside this file the shelf will show (a hint when there is none).
games() { ls "$(dirname "$self")" 2>/dev/null | grep -i -c -E '\.(cci|3ds)$'; }
fresh=0
if ! complete; then
  unpack || exit 1
  fresh=1
fi
before=$(sums)
out=$(sh "$O/install.sh" "$CONF" 2>&1); rc=$?
out=$(printf '%s' "$out" | tr '\n' ' ')
changed=0; [ "$(sums)" = "$before" ] || changed=1
name=$(printf '%s' "$VERSION" | cut -d ' ' -f 1)
if [ "$rc" != 0 ]; then
  log "programs $([ "$fresh" = 1 ] && echo unpacked || echo kept), not on the shelf: $out"
  say "Okarina $name could not be put on the Nintendo 3DS shelf:

$out" >/dev/null
  exit 1
fi
if [ "$fresh" = 1 ]; then
  log "installed: $out"
  hint="When the menu is back, your game is on the Nintendo 3DS shelf."
  [ "$(games)" = 0 ] && hint="Now copy your decrypted dump (.cci or .3ds) into roms/3ds, next to Okarina.sh: it then shows on the Nintendo 3DS shelf."
  say "Okarina $name is installed.

$hint

Your saves stay in $O." >/dev/null
  [ "$changed" = 1 ] && restart_menu
  exit 0
fi
[ "$changed" = 1 ] && log "shelf lines put back: $out"
k=$(say "Okarina $name is installed.

A: back to the menu
Y: uninstall Okarina (your saves stay in $O)" a,y)
if [ "$k" != y ]; then
  [ "$changed" = 1 ] && restart_menu
  exit 0
fi
out=$(sh "$O/install.sh" --uninstall "$CONF" 2>&1); rc=$?
out=$(printf '%s' "$out" | tr '\n' ' ')
if [ "$rc" != 0 ]; then
  log "not uninstalled: $out"
  say "Okarina could not be taken off the shelf:

$out" >/dev/null
  exit 1
fi
say "Okarina is uninstalled.

Your saves stay in $O. Start Okarina again to put it back, or delete Okarina.sh from roms/3ds." >/dev/null
rm -f "$O/VERSION" "$O/pick.sh"
for f in $FILES; do rm -f "$O/$f"; done
log "uninstalled: $out"
restart_menu
exit 0
