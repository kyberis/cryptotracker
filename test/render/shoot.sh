#!/usr/bin/env bash
# Render every screen to PNG into ../../screenshots
set -euo pipefail
cd "$(dirname "$0")"
OUT=${OUT:-build}
DEST=../../screenshots
mkdir -p "$DEST"
shot() { "$OUT/render" "$1" "$2" "$3" "$OUT/tmp.rgb" && python3 -c "
from PIL import Image; import sys
Image.frombytes('RGB',($1,$2),open('$OUT/tmp.rgb','rb').read()).save('$DEST/$4.png')"; echo "$4.png"; }
shot 600 450 dash      1-inicio
shot 600 450 detail-btc 2-detalle-btc
shot 600 450 detail-sol 2b-detalle-sol
shot 600 450 dist      3-distribucion
shot 600 450 market    3b-mercado
shot 600 450 setup     0-sin-configurar
shot 600 450 loading   0b-conectando
shot 450 600 dash      4-vertical-inicio
shot 450 600 detail-eth 4b-vertical-detalle
shot 450 600 dist      4c-vertical-distribucion
shot 450 600 market    4d-vertical-mercado
