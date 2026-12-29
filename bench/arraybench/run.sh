#!/usr/bin/env bash
# Builds the array benchmark in Tenor (LLVM backend) and in C (plain, and with the checks of a safe
# language), then runs each 3 times. Prints picoseconds per array access.
set -euo pipefail
cd "$(dirname "$0")"
TENORC=${TENORC:-/opt/tenor-sdk/bin/tenorc}
B=${BUILD:-../../build/arraybench}
mkdir -p "$B"
"$TENORC" --backend=llvm --opt-level=2 --emit-ll="$B/ArrayBench.ll" --main ArrayBench -o "$B/tenor" ArrayBench.tenor
"$TENORC" --backend=llvm --opt-level=2 --main FinalBench -o "$B/tenor-final" FinalBench.tenor
clang -O2 -march=x86-64-v3 -o "$B/c" arraybench.c
clang -O2 -march=x86-64-v3 -DCHECKED=1 -o "$B/c-checked" arraybench.c
for run in 1 2 3; do for x in tenor tenor-final c c-checked; do echo "== $x (run $run)"; "$B/$x" | tail -n 7; done; done
