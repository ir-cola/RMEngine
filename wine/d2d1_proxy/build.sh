#!/usr/bin/env bash
# Wine 9.0 に足りない D2D1ComputeMaximumScaleFactor (d2d1.dll の 12 番) を足した d2d1.dll を作って、Wine の環境に入れる。
# 使い方: bash wine/d2d1_proxy/build.sh <WINEPREFIX>
#   要るもの: x86_64-w64-mingw32-gcc (apt の gcc-mingw-w64-x86-64)
# 入れた後は WINEDLLOVERRIDES に "d2d1=n" を足して起動する (この d2d1.dll を先に使う)。
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
PREFIX="${1:?WINEPREFIX を渡してください}"
SYS="$PREFIX/drive_c/windows/system32"
WINE_D2D1="/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/d2d1.dll"   # Wine 本来の d2d1 (Ubuntu の場所)
[ -f "$WINE_D2D1" ] || { echo "Wine の d2d1.dll が見つからない: $WINE_D2D1" >&2; exit 1; }
OUT="$(mktemp -d)"
# 1〜11 番は d2d1_wine.dll へ転送し、12 番だけ proxy.c の関数。
x86_64-w64-mingw32-gcc -O2 -shared -s -o "$OUT/d2d1.dll" "$HERE/proxy.c" "$HERE/d2d1.def"
cp "$WINE_D2D1" "$SYS/d2d1_wine.dll"
cp "$OUT/d2d1.dll" "$SYS/d2d1.dll"
rm -rf "$OUT"
echo "d2d1.dll (12 番を足した物) と d2d1_wine.dll を $SYS に入れた"
