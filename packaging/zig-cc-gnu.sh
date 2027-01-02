#!/usr/bin/env bash
set -euo pipefail

# C compiler / linker wrapper for tenorc --cc that targets an older glibc
# version (default: 2.38, the floor of libtenor_ui.a) from a rolling-release
# host like Arch Linux.
#
# - LLVM IR / bitcode compilation (-x ir, *.ll, *.bc) is delegated to clang
#   (zig cc uses a different LLVM version / does not accept -x ir, and
#   IR-to-object lowering has no glibc dependency).
# - C compilation and final linking use `zig cc -target x86_64-linux-gnu.<ver>`.

prev=""
is_compile=0
for arg in "$@"; do
  if [ "$prev" = "-x" ] && [ "$arg" = "ir" ]; then
    exec clang "$@"
  fi
  case "$arg" in
    *.bc|*.ll)
      exec clang "$@"
      ;;
    -c|-E|-S)
      is_compile=1
      ;;
  esac
  prev="$arg"
done

args=()
for arg in "$@"; do
  case "$arg" in
    -march=x86-64*)
      cpu="${arg#-march=}"
      args+=("-march=${cpu//-/_}")
      ;;
    -Wl,--push-state,--as-needed)
      args+=("-Wl,--as-needed")
      ;;
    -Wl,--pop-state)
      args+=("-Wl,--no-as-needed")
      ;;
    *)
      args+=("$arg")
      ;;
  esac
done

args+=(-fno-sanitize=undefined)
if [ "$is_compile" -eq 0 ]; then
  args+=("-lunwind")
fi

exec zig cc -target "x86_64-linux-gnu.${TINE_GLIBC_VERSION:-2.38}" "${args[@]}"
