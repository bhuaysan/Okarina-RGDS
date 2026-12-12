# "Uninstall Okarina" on BananaOS's "Nintendo 3DS" shelf: takes Okarina off the shelf again (install.sh --uninstall)
# with no terminal (ROADMAP D64). The player copies this file into /data/roms/3ds; the shelf
# lists it as "Uninstall Okarina". BananaOS's run-3ds starts a .sh that names no Pocket Native game
# with bash, cwd /, its output only in /data/banana/logs/banana-ui.log (no message box), so the
# line also goes to /data/okarina/logs/install.log. The menu merges systems.conf only when it
# starts (banana-ui-session runs systems-merge, then execs banana-ui; inittab respawns it): after
# a run that worked, banana-ui is ended 2 s later, detached, and init starts the menu anew.
# Observed on the RG DS Plus (BananaOS 0.7.0): both panels and the joypad back, the new list read.
# OKARINA_DIR stands in for /data/okarina in tests/app/check-banana.sh.
O=${OKARINA_DIR:-/data/okarina}
if [ ! -f "$O/install.sh" ]; then
  echo "Uninstall Okarina: no $O/install.sh: the folder okarina is not on the card (its README.txt says where)"
  exit 1
fi
out=$(sh "$O/install.sh" --uninstall 2>&1); rc=$?
line="Uninstall Okarina: $(printf '%s' "$out" | tr '\n' ' ')"
echo "$line"
mkdir -p "$O/logs" && echo "$(date '+%Y-%m-%d %H:%M:%S') $line" >>"$O/logs/install.log"
[ "$rc" = 0 ] || exit 1
setsid sh -c 'sleep 2; kill $(pidof banana-ui) 2>/dev/null' </dev/null >/dev/null 2>&1 &
exit 0
