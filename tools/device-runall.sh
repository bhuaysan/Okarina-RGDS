# Runs on the RG DS (Android's sh), from a directory tools/device-suite.sh staged: every t_, s_,
# f_ and c_ program REPS times (default 10), judged the way tests/guest/run.sh judges it, plus the
# check that each run printed "guest: net seccomp=on": a run without it is a failed run, whatever
# else it printed. Results go to rr.txt in the run directory, one line per program
# ("T|S|F|C <name> pass=<k>/<REPS> seccomp=<k>/<REPS>", "killed=" for c_), before it a "FAILRUN"
# line per failing run (its exit code, "seccomp=off" when the line was missing) followed by the
# last 6 lines of that run's output without its "svc " trace lines, and "DONE" last. Each run gets a fresh save directory under save/; nothing
# is deleted on the device, so a second run needs a fresh staged directory.
cd "$(dirname "$0")" || exit 2
REPS=${REPS:-10}
# Android's toybox grep has no "\|" in a basic regex (it never matches there), so every
# alternation below is grep -E; refuse to count anything if even that does not hold.
printf 'debug: FAIL x\n' | grep -qE 'PASS|FAIL' || { echo "runall: ERROR grep -E has no alternation"; exit 2; }
# A hung guest is killed after 30 s like run-guest.sh does on the host (exit 137, a failure);
# the deliberate SIGSEGVs of c_* leave no core files.
ulimit -c 0
T="timeout -s KILL 30"
R=rr.txt
if [ -e save ]; then echo "runall: ERROR save/ exists; push a fresh staged directory" | tee $R; exit 2; fi
: >$R; mkdir save
ROMFS=romfs.bin:0x1000:0x1800
TREE=romfs-tree.bin:$(cat romfs-tree.range)
# sd <name> <run>: a fresh save dir with the fixtures of save.lst (read.bin, a symlink, a FIFO).
sd() {
  d=save/$1.$2; mkdir -p $d
  l=$(grep -a "^$1|" save.lst | head -n 1)
  if [ -n "$l" ]; then
    mkdir -p $d/savedata
    sf=$(echo "$l" | cut -d'|' -f2); sl=$(echo "$l" | cut -d'|' -f3); sp=$(echo "$l" | cut -d'|' -f4)
    [ -n "$sf" ] && printf '%s\n' "$sf" >$d/savedata/read.bin
    [ -n "$sl" ] && ln -s read.bin $d/savedata/$sl
    [ -n "$sp" ] && mkfifo $d/savedata/$sp
  fi
  echo $d
}
# sec: count the run's seccomp line; sc=1 when it was there. Every verdict below requires sc=1.
sec() { if grep -aq '^guest: net seccomp=on' out.txt; then s=$((s+1)); sc=1; else sc=0; fi; }
fail() {
  m=; [ $sc -eq 1 ] || m=" seccomp=off"
  echo "FAILRUN $n run$i rc=$rc$m $1" >>$R; grep -av '^svc ' out.txt | tail -6 >>$R
}

for e in t_*.elf; do n=${e%.elf}; short=${n#t_}; ok=0; s=0; i=0 # the host passes t_* no --input-script
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    $T ./guest $e --romfs $ROMFS --save-dir $d --title usa >out.txt 2>&1; rc=$?; sec
    if [ $sc -eq 1 ] && [ $rc -eq 0 ] && grep -aq "^debug: PASS $short\$" out.txt && ! grep -aqE 'FAIL|STOP' out.txt
    then ok=$((ok+1)); else fail ""; fi
  done; echo "T $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done

while IFS='|' read -r n want; do ok=0; s=0; i=0
  inp=; [ -e $n.input ] && inp="--input-script $n.input"
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    $T ./guest $n.elf --romfs $ROMFS --save-dir $d $inp --title usa >out.txt 2>&1 </dev/null; rc=$?; sec
    stop=$(grep -a '^guest: STOP ' out.txt | head -n 1)
    if [ $sc -eq 1 ] && [ $rc -eq 3 ] && echo "$stop" | grep -aqF -- "$want" && ! grep -aqE '^debug: PASS|^debug: FAIL' out.txt
    then ok=$((ok+1)); else fail "want=[$want] got=[$stop]"; fi
  done; echo "S $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done <expect.lst

while IFS='|' read -r n fr tree; do short=${n#f_}; ok=0; s=0; i=0
  rf=$ROMFS; [ "$tree" = tree ] && rf=$TREE
  inp=; [ -e $n.input ] && inp="--input-script $n.input"
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    $T ./guest $n.elf --romfs $rf --save-dir $d --frames $fr $inp --title usa >out.txt 2>&1 </dev/null; rc=$?; sec
    last=$(grep -a '^guest: ' out.txt | tail -n 1)
    if [ $sc -eq 1 ] && [ $rc -eq 4 ] && [ "$last" = "guest: END after $fr frames" ] && grep -aq "^debug: PASS $short\$" out.txt &&
       ! grep -aqE 'FAIL|STOP' out.txt
    then ok=$((ok+1)); else fail "last=[$last]"; fi
  done; echo "F $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done <frames.lst

# Every program runs as tests/guest/run-one.sh runs it: --title usa, plus that group's --romfs,
# --save-dir, --frames and --input-script (tests/tools/run.sh compares the option names per group).
# The one difference: c_* also gets --save-dir, the host's default build/save is not writable here.
# c_*: the kill (139) comes after "debug: VRAM read" and exactly one named line (round 239, as
# tests/guest/run.sh abort_re); no other "guest: STOP". The sources' "// expect-stop:" text is not
# staged, so it is not compared here.
abort_re='^guest: STOP data abort at pc 0x[0-9a-f]\{8\} (guest code), address 0x[0-9a-f]\{8\}, lr 0x[0-9a-f]\{8\}, thread slot [0-9]* (SIGSEGV)$'
for e in c_*.elf; do n=${e%.elf}; ok=0; s=0; i=0
  inp=; [ -e $n.input ] && inp="--input-script $n.input"
  while [ $i -lt $REPS ]; do i=$((i+1))
    d=$(sd $n $i)
    $T ./guest $e --save-dir $d $inp --title usa >out.txt 2>&1; rc=$?; sec
    if [ $sc -eq 1 ] && [ $rc -eq 139 ] && grep -aq '^debug: VRAM read$' out.txt &&
       [ "$(grep -ac '^guest: STOP ' out.txt)" -eq 1 ] && [ "$(grep -ac "$abort_re" out.txt)" -eq 1 ] &&
       ! grep -aqE '^debug: PASS|^debug: FAIL' out.txt
    then ok=$((ok+1)); else fail ""; fi
  done; echo "C $n killed=$ok/$REPS seccomp=$s/$REPS" >>$R; done
echo DONE >>$R
