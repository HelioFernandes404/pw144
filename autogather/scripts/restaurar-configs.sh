#!/usr/bin/env bash
# Restaura o configs.pck original do cliente a partir de autogather/backup/.
set -euo pipefail
A="$(cd "$(dirname "$0")/.." && pwd)"
G="$A/../The Classic PW 1.4.4"

if pgrep -fi elementclient >/dev/null; then
  echo "Feche o jogo antes de restaurar." >&2
  exit 1
fi
(cd "$A/backup" && md5sum -c --quiet configs.pck.original.md5)
cp --preserve=timestamps "$A/backup/configs.pck.original" "$G/configs.pck"
cmp "$A/backup/configs.pck.original" "$G/configs.pck"
echo "configs.pck original restaurado."
