#!/bin/bash
# Called by catalogue.sh --check-state. Use fresh directories and the
# same complete capture with all available poses for every decoder.
set -euo pipefail
base=$PWD/build/vk
tmp=$(mktemp -d "$base/check-state.XXXXXX")
for mode in reference table pages; do
  mkdir "$tmp/$mode"
  (
    cd "$tmp/$mode"
    unset REUSE_STATE STATE_TABLE TEXTURE_PAGES
    if [[ $mode != reference ]]; then export REUSE_STATE=1 STATE_TABLE=1; fi
    if [[ $mode == pages ]]; then export TEXTURE_PAGES=1; fi
    "$base/fight/catalogue" "$base/encounter/state/renderer.bin" \
      "$base"/encounter/cap/{capture,index}.bin --draw-stream 2>../"$mode".log \
      | sha256sum >draws.sha256
    tail -2 ../"$mode".log
  )
done
diff -qr "$tmp/reference" "$tmp/table"
diff -qr "$tmp/reference" "$tmp/pages"
echo "Identical draw streams and assets in $tmp"
