# tests/rom/lib.sh: sourced by the ROM-stage checks that read the ROM container with romtool
# (ROADMAP item 79). A check gets ELF, GUEST, ROM and OUT from tests/rom/run.sh. Here:
#   rt_init            sets ROMFILE and ROMTOOL; or exits 0 with a named skip
#   rt <verb>          romtool's output (`tree` with every path), printed from a per-stage cache
#                      (the stage clears it), so the seconds `verif` takes are paid once per
#                      stage, not once per check
#   rt_field <verb> <pattern>   the text after a `  ok    <pattern>   ` line of that output
ROMFILE=${ROM%:*:*}
# title_facts: the row of runtime/guest/title.cpp for $REGION (usa when unset; tests/rom/run.sh sets
# it from the ROM's product code): TITLE_OPT (--title's name), TITLE_NAME (the guest's messages),
# POLL_SITE, DIV_FRAME, DIV_PRESENT, PANEL_1..3 (the patch sites; docs/spikes/S38-regions.md).
title_facts() {
  case ${REGION:-usa} in
    usa) TITLE_OPT=usa TITLE_NAME="USA Rev 1" POLL_SITE=0x00494BE4 DIV_FRAME=0x0041AF74 DIV_PRESENT=0x003FD3C4
         PANEL_1=0x00478F30 PANEL_2=0x00478FD8 PANEL_3=0x0047905C ;;
    eur) TITLE_OPT=eur TITLE_NAME="EUR" POLL_SITE=0x00494C04 DIV_FRAME=0x0041AF98 DIV_PRESENT=0x003FD3C4
         PANEL_1=0x00478F50 PANEL_2=0x00478FF8 PANEL_3=0x0047907C ;;
    jpn) TITLE_OPT=jpn TITLE_NAME="JPN" POLL_SITE=0x00494BBC DIV_FRAME=0x0041AF4C DIV_PRESENT=0x003FD3C4
         PANEL_1=0x00478F08 PANEL_2=0x00478FB0 PANEL_3=0x00479034 ;;
    *) echo "FAIL: unknown REGION ${REGION}"; exit 1 ;;
  esac
}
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
