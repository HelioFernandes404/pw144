#!/usr/bin/env bash
# Gera um configs.pck a partir do original do backup mais uma pasta de patch, e confere o resultado:
# cada arquivo do patch esta no PCK novo com o mesmo conteudo e nenhuma outra entrada mudou.
# uso: gerar-pck.sh <pasta-patch> <saida.pck>
set -euo pipefail
A="$(cd "$(dirname "$0")/.." && pwd)"
ORIG="$A/backup/configs.pck.original"
pck() { node "$A/tools/pck.js" "$@"; }

[[ $# -eq 2 && -d $1 ]] || { echo "uso: $0 <pasta-patch> <saida.pck>" >&2; exit 2; }
PATCH="$(realpath "$1")"
OUT="$2"

(cd "$A/backup" && md5sum -c --quiet configs.pck.original.md5)
mkdir -p "$(dirname "$OUT")"
pck replace "$ORIG" "$OUT" "$PATCH"

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
pck md5 "$ORIG" | tr 'A-Z' 'a-z' | sort > "$tmp/orig"
pck md5 "$OUT" | tr 'A-Z' 'a-z' | sort > "$tmp/novo"
(cd "$PATCH" && find . -type f -printf '%P\n') | sort | while IFS= read -r p; do
  printf '%s\t%s\n' "$(md5sum < "$PATCH/$p" | cut -c1-32)" "$(printf '%s' "$p" | tr '/A-Z' '\\a-z')"
done | sort > "$tmp/patch"

falta="$(comm -23 "$tmp/patch" "$tmp/novo")"
cut -f2 "$tmp/patch" > "$tmp/patch.paths"
awk -F'\t' 'NR == FNR { skip[$1] = 1; next } !($2 in skip)' "$tmp/patch.paths" "$tmp/orig" > "$tmp/resto"
mudou="$(comm -23 "$tmp/resto" "$tmp/novo")"
if [[ -n $falta || -n $mudou ]]; then
  [[ -n $falta ]] && printf 'arquivo do patch ausente ou diferente no PCK:\n%s\n' "$falta" >&2
  [[ -n $mudou ]] && printf 'entrada fora do patch mudou ou sumiu:\n%s\n' "$mudou" >&2
  rm -f "$OUT"
  exit 1
fi
echo "ok: $(wc -l < "$tmp/patch") arquivo(s) do patch, $(wc -l < "$tmp/resto") entradas originais intactas -> $OUT"
