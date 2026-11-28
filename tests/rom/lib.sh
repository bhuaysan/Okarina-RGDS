# tests/rom/lib.sh: sourced by the ROM-stage checks that read the ROM container with romtool
# (ROADMAP item 79). A check gets ELF, GUEST, ROM and OUT from tests/rom/run.sh. Here:
#   rt_init            sets ROMFILE and ROMTOOL; or exits 0 with a named skip
#   rt <verb>          romtool's output (`tree` with every path), printed from a per-stage cache
#                      (the stage clears it), so the seconds `verif` takes are paid once per
#                      stage, not once per check
#   rt_field <verb> <pattern>   the text after a `  ok    <pattern>   ` line of that output
ROMFILE=${ROM%:*:*}
rt_init() {
  ROMTOOL=$(dirname "$(dirname "$ELF")")/romtool
  if [ ! -f "$ROMFILE" ]; then echo "skip no ROM at $ROMFILE"; exit 0; fi
  if [ ! -x "$ROMTOOL" ]; then echo "skip no romtool at $ROMTOOL"; exit 0; fi
  RTC=$(dirname "$OUT")/romtool-cache
  mkdir -p "$RTC"
}
rt() {
  f="$RTC/$1"
  if [ ! -s "$f" ]; then
    more=""; [ "$1" = tree ] && more="--limit 5000"
    # shellcheck disable=SC2086
    "$ROMTOOL" "$1" "$ROMFILE" $more >"$f.tmp" 2>&1 || { cat "$f.tmp"; echo "romtool $1 failed"; exit 1; }
    mv "$f.tmp" "$f"
  fi
  cat "$f"
}
rt_field() { rt "$1" | sed -n "s/^  ok    $2  *//p" | head -n 1; }
