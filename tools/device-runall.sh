# Runs on the RG DS (Android's sh), from a directory tools/device-suite.sh staged: every t_, s_,
# f_ and c_ program REPS times (default 10), judged the way tests/guest/run.sh judges it, plus the
# check that each counted run printed "guest: net seccomp=on". Results go to rr.txt in the run
# directory, one line per program ("T|S|F|C <name> pass=<k>/<REPS> seccomp=<k>/<REPS>"), the tail
# of every failing run, and "DONE" last. Each run gets a fresh save directory under save/; nothing
# is deleted on the device, so a second run needs a fresh staged directory.
cd "$(dirname "$0")" || exit 2
REPS=${REPS:-10}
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
sec() { grep -aq '^guest: net seccomp=on' out.txt && s=$((s+1)); }
fail() { echo "FAILRUN $n run$i rc=$rc $1" >>$R; grep -av '^svc ' out.txt | tail -6 >>$R; }

for e in t_*.elf; do n=${e%.elf}; short=${n#t_}; ok=0; s=0; i=0
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    ./guest $e --romfs $ROMFS --save-dir $d >out.txt 2>&1; rc=$?; sec
    if [ $rc -eq 0 ] && grep -aq "^debug: PASS $short\$" out.txt && ! grep -aq 'FAIL\|STOP' out.txt
    then ok=$((ok+1)); else fail ""; fi
  done; echo "T $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done

while IFS='|' read -r n want; do ok=0; s=0; i=0
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    ./guest $n.elf --romfs $ROMFS --save-dir $d >out.txt 2>&1 </dev/null; rc=$?; sec
    stop=$(grep -a '^guest: STOP ' out.txt | head -n 1)
    if [ $rc -eq 3 ] && echo "$stop" | grep -aqF -- "$want" && ! grep -aq '^debug: PASS\|^debug: FAIL' out.txt
    then ok=$((ok+1)); else fail "want=[$want] got=[$stop]"; fi
  done; echo "S $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done <expect.lst

while IFS='|' read -r n fr tree; do short=${n#f_}; ok=0; s=0; i=0
  rf=$ROMFS; [ "$tree" = tree ] && rf=$TREE
  inp=; [ -e $n.input ] && inp="--input-script $n.input"
  while [ $i -lt $REPS ]; do i=$((i+1)); d=$(sd $n $i)
    ./guest $n.elf --romfs $rf --save-dir $d --frames $fr $inp >out.txt 2>&1 </dev/null; rc=$?; sec
    last=$(grep -a '^guest: ' out.txt | tail -n 1)
    if [ $rc -eq 4 ] && [ "$last" = "guest: END after $fr frames" ] && grep -aq "^debug: PASS $short\$" out.txt &&
       ! grep -aq 'FAIL\|STOP' out.txt
    then ok=$((ok+1)); else fail "last=[$last]"; fi
  done; echo "F $n pass=$ok/$REPS seccomp=$s/$REPS" >>$R; done <frames.lst

for e in c_*.elf; do n=${e%.elf}; ok=0; s=0; i=0
  inp=; [ -e $n.input ] && inp="--input-script $n.input"
  while [ $i -lt $REPS ]; do i=$((i+1))
    ./guest $e $inp >out.txt 2>&1; rc=$?; sec
    if [ $rc -eq 139 ] && grep -aq '^debug: VRAM read$' out.txt && ! grep -aq '^debug: PASS\|^debug: FAIL\|^guest: STOP' out.txt
    then ok=$((ok+1)); else fail ""; fi
  done; echo "C $n killed=$ok/$REPS seccomp=$s/$REPS" >>$R; done
echo DONE >>$R
