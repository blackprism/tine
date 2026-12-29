#!/usr/bin/env bash
# build-macos.sh: builds tine for macOS from Linux (dev/tenor-macos.py: the C emitted by tenorc --fast,
# rewritten for Mach-O and arm64, compiled with zig cc).
#
#   dev/build-macos.sh                 build/macos/tine-macos-arm64.tar.gz (Apple Silicon, native)
#   ARCH=x86_64 dev/build-macos.sh     build/macos/tine-macos-x86_64.tar.gz (Intel Macs)
#   OPT=2 dev/build-macos.sh           optimized program (-O2; OPT=0..3): 10 times smaller, faster; about 2
#                                      minutes (tenorc splits the C of tine in some 30 units, compiled at once)
#   CHECK=1 dev/build-macos.sh         also build/macos/tine-linux-ARCH: the same rewritten C built for
#                                      Linux, to run here (arm64: under qemu-aarch64, static)
#
# tenorc --fast: -O0 for the program, the precompiled runtime at -O2 (what the C backend of the SDK
# offers for a target it does not know: the analyses of the optimized builds read Linux objects).
#
# Needs: tenorc (TENOR_SDK, default /opt/tenor-sdk), zig (it brings the macOS libc), python3, nm, and the
# tree-sitter CLI when grammar/tenor/src/parser.c (not versioned) has not been generated yet.
# The archive holds libexec/tine, runtime/ (the Tenor grammar compiled for macOS, queries, themes) and
# bin/tine, a script that runs libexec/tine with TINE_RUNTIME set to that runtime/ (without /proc,
# tine cannot find the folder of its executable). The grammars of the other languages are fetched and
# compiled on the Mac: bin/tine --grammar fetch, then bin/tine --grammar build (git and cc: the
# command line tools of Xcode), into ~/.config/tine/runtime/grammars.
# Known limits on macOS: no --gui window and no native image decoding (tenor-ui exists for Linux only in
# the SDK: its functions are stubs); on arm64, no virtual threads (the runtime has them on x86_64 only;
# tine does not use them); stack traces name the functions, without line numbers (--fast).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
sdk="${TENOR_SDK:-/opt/tenor-sdk}"
export TENORC="${TENORC:-$sdk/bin/tenorc}"
arch="${ARCH:-arm64}"
opt=()
case "${OPT:-}" in
    "") ;;
    0|1|2|3) opt=(--opt "$OPT") ;;
    *) echo "build-macos: OPT is 0, 1, 2 or 3" >&2; exit 1 ;;
esac
case "$arch" in
    arm64) zig_target=aarch64-macos.11.0 ;;
    x86_64) zig_target=x86_64-macos.11.0 ;;
    *) echo "build-macos: ARCH is arm64 or x86_64" >&2; exit 1 ;;
esac
out="$root/build/macos"

command -v zig >/dev/null || { echo "build-macos: zig is needed (https://ziglang.org)" >&2; exit 1; }
[ -x "$TENORC" ] || { echo "build-macos: tenorc not found at $TENORC (TENOR_SDK or TENORC)" >&2; exit 1; }

tenorc_args=(--fast
    --library="$sdk/lib/tenor-tui.folio" --library="$sdk/lib/tenor-ui.folio" --library="$sdk/lib/tenor-svg.folio"
    --main=tine.term.Main src)

rm -rf "$out/tine" "$out/tine-macos-$arch.tar.gz" "$out/tine-linux-$arch"
mkdir -p "$out/tine/bin" "$out/tine/libexec"
cd "$root"
if [ "${CHECK:-0}" = 1 ]; then
    python3 dev/tenor-macos.py build --target "linux-$arch" --output "$out/tine-linux-$arch" "${opt[@]}" -- "${tenorc_args[@]}"
fi
python3 dev/tenor-macos.py build --target "macos-$arch" --output "$out/tine/libexec/tine" "${opt[@]}" \
    --stub-fail "tu_window_create=tine: --gui is not available on macOS (the Tenor SDK has no macOS tenor-ui)" \
    -- "${tenorc_args[@]}"

echo "build-macos: runtime (Tenor grammar for macOS $arch)"
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$out/zig-cache}"
export ZIG_LOCAL_CACHE_DIR="$ZIG_GLOBAL_CACHE_DIR"
cp -r runtime "$out/tine/runtime"
rm -f "$out/tine/runtime/grammars/"*.so
if [ ! -f grammar/tenor/src/parser.c ]; then
    # Not versioned: generated from grammar.js, as tenorc --build driver -- grammar does.
    command -v tree-sitter >/dev/null || {
        echo "build-macos: grammar/tenor/src/parser.c is missing and the tree-sitter CLI is not found" >&2
        exit 1
    }
    echo "build-macos: tree-sitter generate (grammar/tenor/src/parser.c)"
    (cd grammar/tenor && tree-sitter generate)
fi
grammar=(grammar/tenor/src/parser.c)
[ -f grammar/tenor/src/scanner.c ] && grammar+=(grammar/tenor/src/scanner.c)
zig cc -target "$zig_target" -O2 -shared -fPIC -I grammar/tenor/src "${grammar[@]}" \
    -o "$out/tine/runtime/grammars/tenor.so"
cat > "$out/tine/bin/tine" <<'SCRIPT'
#!/bin/sh
# Runs tine with its runtime/ (queries, themes, Tenor grammar): macOS has no /proc for tine to find it.
here=$0
while [ -L "$here" ]; do
    link=$(readlink "$here")
    case "$link" in
        /*) here=$link ;;
        *) here=$(dirname "$here")/$link ;;
    esac
done
top=$(cd "$(dirname "$here")/.." && pwd -P)
TINE_RUNTIME="${TINE_RUNTIME:-$top/runtime}" exec "$top/libexec/tine" "$@"
SCRIPT
chmod +x "$out/tine/bin/tine"
rm -rf "$out/zig-cache"

tar -C "$out" -czf "$out/tine-macos-$arch.tar.gz" tine
file "$out/tine/libexec/tine" "$out/tine/runtime/grammars/tenor.so" 2>/dev/null || true
echo "build-macos: $out/tine-macos-$arch.tar.gz"
