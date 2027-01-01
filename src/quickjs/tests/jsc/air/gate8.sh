set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/../.." && pwd)
mode=${MODE:-asan}
case $mode in
  asan) flags=(-O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined) ;;
  plain) flags=(-O2) ;;
  *) echo "unknown Air mode $mode" >&2; exit 2 ;;
esac
case $(uname -m) in
  x86_64|amd64) host=x64 ;;
  aarch64|arm64) host=arm64 ;;
  *) echo "unsupported host for testair" >&2; exit 2 ;;
esac
if [ -z "${OUT:-}" ]; then OUT=$(mktemp -d); trap 'rm -r "$OUT"' EXIT; fi
mkdir -p "$OUT"
out=$(cd "$OUT" && pwd)/$mode
emu=${GATE8_EMULATOR_ROOT:-$here}
if [[ $emu != /* ]]; then emu=$PWD/$emu; fi
cd "$root"
cc=${CC:-clang}
common=(-std=gnu23 -g1 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -funsigned-char -Wall -Wno-unused-function -Ijsc/borders -I.)
read -ra extra < "$here/testair.flags"
mapfile -t sources < "$here/testair.sources"
export ASAN_OPTIONS=detect_stack_use_after_return=0:allocator_may_return_null=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}
export UBSAN_OPTIONS=print_stacktrace=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}
read -ra archs <<< "${ARCHS:-$host}"
(( ${#archs[@]} )) || exit 2
for arch in "${archs[@]}"; do
  backend=native
  if [ "$arch" != "$host" ]; then
    [ "$host:$arch" = x64:arm64 ] || { echo "cannot run $arch on $host" >&2; exit 2; }
    backend=emulated
  fi
  dir=$out/$arch/air-$backend
  mkdir -p "$dir"
  echo "== testair $arch $backend $mode"
  target=()
  objects=()
  threads=2
  if [ "$backend" = emulated ]; then
    emu=$(cd -P "$emu" && pwd -P)
    inputs=$(mktemp -d "$dir/inputs.XXXXXX")
    mkdir "$inputs/llint"
    for file in arm64_on_host.h arm64_step.h half.h llint/arm64_run.c; do
      [ -f "$emu/$file" ] || { echo "missing $file in $emu, set GATE8_EMULATOR_ROOT to the joined tests/jsc directory" >&2; exit 2; }
      cp -L "$emu/$file" "$inputs/$file"
    done
    (cd -P "$inputs" && sha256sum --check "$here/air/emulator.sha256")
    threads=1
    target=(-DLOKMA_AIR_EMULATOR -include "$inputs/arm64_on_host.h")
    "$cc" "${flags[@]}" -I"$inputs" "${common[@]}" -fno-sanitize=alignment -c "$here/air/emulator.c" -o "$dir/emulator.o"
    objects+=("$dir/emulator.o")
  fi
  "$cc" "${flags[@]}" "${common[@]}" -c "$here/shell/standins.c" -o "$dir/standins.o"
  "$cc" "${flags[@]}" "${common[@]}" "${extra[@]}" "${target[@]}" "$here/testair.c" "${sources[@]}" "$here/shell/shell.c" "$dir/standins.o" "${objects[@]}" -lm -lpthread -o "$dir/testair"
  [ -z "${BUILD_ONLY:-}" ] || continue
  for level in 0 1 2; do
    log=$dir/O$level.log
    if ! TEST_THREADS=$threads "$dir/testair" "-O$level" > "$log" 2>&1; then
      tail -20 "$log" >&2
      exit 1
    fi
    summary=$(tail -1 "$log")
    echo "testair $arch $backend $mode -O$level $summary"
    [[ $summary =~ ^([0-9]+)' tests, 0 failed'$ ]] || exit 1
    minimum=30
    if [ "$arch" = x64 ]; then minimum=36; fi
    (( BASH_REMATCH[1] >= minimum )) || exit 1
  done
done
