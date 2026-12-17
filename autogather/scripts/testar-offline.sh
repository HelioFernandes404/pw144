#!/usr/bin/env bash
# Testes offline: sintaxe Lua 5.1 dos patches e cenarios do simulador (sim/testes/*.lua).
set -euo pipefail
A="$(cd "$(dirname "$0")/.." && pwd)"
export AG_ROOT="$A"
export LUA_PATH="$A/sim/?.lua;;"

find "$A"/patch-* -name '*.lua' -print0 | xargs -0 -n1 luac5.1 -p

falhas=0
for t in "$A"/sim/testes/*.lua; do
  echo "== $(basename "$t")"
  lua5.1 "$t" || falhas=$((falhas + 1))
done
if ((falhas)); then
  echo "testes offline: $falhas arquivo(s) com falha" >&2
  exit 1
fi
echo "testes offline: ok"
