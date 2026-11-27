# The title route against the Azahar reference (ROADMAP item 81, tools/route-compare.sh): our
# frames 120, 250 and 600, rendered from a fresh recording, against the references named in
# docs/input/title.checkpoints, per checkpoint within its tolerance. Skipped by name when
# build/reference/ (frames of the game, never in the repository) is not there. Runs the guest
# for 601 frames.
# expect: picture: END
COMMON=$(git rev-parse --git-common-dir)
MAIN=$(cd "$COMMON/.." && pwd)
RF=${REF:-$MAIN/build/reference}
if [ ! -d "$RF/azahar-title" ]; then
  echo "skip no reference frames in $RF/azahar-title"
  exit 0
fi
python3 -c 'import PIL, numpy' 2>/dev/null || { echo "skip python3 with PIL and numpy is missing"; exit 0; }
sh tools/route-compare.sh title
