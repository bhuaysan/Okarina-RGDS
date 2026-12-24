# Sourced by the guest and APK builds. Preserve source order when linking.
# ndk_link <NDK driver> <output> <compile flags> <link flags> <sources...>
ndk_link() (
  set -eu
  driver=$1 output=$2 flags=$3 link=$4
  shift 4
  # The NDK driver is a shell wrapper. Let ccache see the real compiler and target.
  target=${driver##*/}
  target=${target%-clang++}
  compiler=${driver%/*}/clang++
  dir="$output.obj"
  for src do
    case "$src" in
      *.o|*.a) obj=$src ;;
      *)
        obj="$dir/$src.o"
        mkdir -p "${obj%/*}"
        case "$src" in
          *.s) "$driver" -g -c "$src" -o "$obj" ;;
          *) sh tools/compile.sh "$compiler" --target="$target" $flags -c "$src" -o "$obj" ;;
        esac ;;
    esac
    shift
    set -- "$@" "$obj"
  done
  "$driver" -o "$output" "$@" $link
)
