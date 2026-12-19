#!/usr/bin/env bash
# RM_Engine を Linux + Wine (GPU なし / ソフト描画) で動かせるか確かめる実験。
# 使い方: bash wine/run_wine_test.sh        （このブランチのルートで）
# 結果は wine/out/ に出る: env.txt, steps.log, install.log, rmtests.txt, rm_engine_wine.log, shot_*.png, windows.txt
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${OUT_DIR:-$ROOT/wine/out}"   # 出力先 (OUT_DIR で変えられる)
mkdir -p "$OUT"
log() { echo "[$(date +%T)] $*" | tee -a "$OUT/steps.log"; }
SUDO=""; [ "$(id -u)" -ne 0 ] && SUDO="sudo"
# Wine 9.0 (Ubuntu 24.04) は TMPDIR が設定されていると起動直後に "free(): invalid pointer" で落ちる。
# Claude のクラウド環境は TMPDIR=/tmp が入っているので外す（2026-12-17 の実験で判明）。
unset TMPDIR
# 日本語のファイル名 (例: プラグインのテンプレートの「ナビの範囲.rmnav」) を Wine が扱えるように UTF-8 のロケールにする。
# POSIX のままだと「ゲーム制作 × 地形 / ナビゲーション」のインストールが "Invalid name." で失敗する。
export LANG=C.UTF-8
# 落ちたときに winedbg が立ち上がって止まったままになるのを防ぐ (RMTests が 15 分の時間切れまで待たされた)。
export WINEDLLOVERRIDES="winedbg.exe=d"

# ---- 1. 環境の情報
{
  echo "== uname"; uname -a
  echo "== os"; cat /etc/os-release 2>/dev/null
  echo "== cpu"; nproc; grep -m1 "model name" /proc/cpuinfo
  echo "== mem"; free -h
  echo "== disk"; df -h "$ROOT"
  echo "== kvm / dri"; ls -l /dev/kvm /dev/dri 2>&1
} > "$OUT/env.txt" 2>&1
log "env.txt を書いた"

# ---- 2. Wine と仮想画面を入れる（64bit のアプリなので i386 は入れない）
if ! command -v wine >/dev/null 2>&1; then
  log "apt で wine / xvfb などを入れる"
  export DEBIAN_FRONTEND=noninteractive
  $SUDO apt-get update >"$OUT/install.log" 2>&1
  $SUDO apt-get install -y --no-install-recommends \
      wine wine64 xvfb xauth x11-utils xdotool imagemagick \
      libgl1-mesa-dri mesa-utils fonts-noto-cjk winbind ca-certificates \
      gcc-mingw-w64-x86-64 >>"$OUT/install.log" 2>&1 \
    || { log "apt install 失敗 (install.log を見る)"; exit 1; }
fi
log "wine: $(wine --version 2>&1)"

# ---- 3. 仮想画面 (Xvfb) を立てる
export DISPLAY=:99
if ! xdpyinfo -display :99 >/dev/null 2>&1; then
  Xvfb :99 -screen 0 1920x1080x24 -nolisten tcp >"$OUT/xvfb.log" 2>&1 &
  sleep 2
fi
export LIBGL_ALWAYS_SOFTWARE=1           # GPU が無いので Mesa の llvmpipe (CPU 描画)
glxinfo -B > "$OUT/glxinfo.txt" 2>&1 || true
log "OpenGL: $(grep -m1 'OpenGL renderer' "$OUT/glxinfo.txt" 2>/dev/null)"

# ---- 4. Wine の初期化
export WINEPREFIX="${WINEPREFIX:-$HOME/.wine-rme}"
export WINEARCH=win64
if [ ! -d "$WINEPREFIX" ]; then
  log "wineboot（初回は 1〜2 分）"
  WINEDEBUG=-all timeout 300 wineboot -i >"$OUT/wineboot.log" 2>&1
  wineserver -w
fi

BIN="$ROOT/bin"

# (任意) Microsoft の d3dcompiler_47.dll を使う。Wine 内蔵の HLSL コンパイラは atan2 や Buffer などに未対応で、
# シェーダーのテストが 16 件落ちる。D3DCOMPILER_DLL=<d3dcompiler_47.dll のパス> を渡すと system32 に置いて優先する。
if [ -n "${D3DCOMPILER_DLL:-}" ] && [ -f "$D3DCOMPILER_DLL" ]; then
  cp "$D3DCOMPILER_DLL" "$WINEPREFIX/drive_c/windows/system32/d3dcompiler_47.dll"
  export WINEDLLOVERRIDES="$WINEDLLOVERRIDES;d3dcompiler_47=n"
  log "d3dcompiler_47.dll を Microsoft 製に差し替えた"
fi
# Wine 9.0 の d2d1.dll には 12 番 (D2D1ComputeMaximumScaleFactor) が無く、エディターは最初のクリックで止まる。
# その 1 関数を足した d2d1.dll を作って入れる (ほかの関数は Wine 本来の d2d1 へ転送。wine/d2d1_proxy/)。
# USE_D2D1_PROXY=0 で入れない (Wine 本来の d2d1 のまま。12 番を呼ばなくなった exe の確認用・2026-12-20)。
if [ "${USE_D2D1_PROXY:-1}" = "0" ]; then
  log "d2d1.dll は Wine 本来のまま (USE_D2D1_PROXY=0)"
elif command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 && bash "$ROOT/wine/d2d1_proxy/build.sh" "$WINEPREFIX" >>"$OUT/steps.log" 2>&1; then
  export WINEDLLOVERRIDES="$WINEDLLOVERRIDES;d2d1=n"
  log "d2d1.dll を 12 番を足した物にした"
else
  log "d2d1.dll を作れなかった (mingw が無い?)。エディターはクリックで止まる"
fi
# (任意) テストはビルドした PC のソースの場所 (C:\Users\akatu\Desktop\school\RM_Engine) からデータを読む。
# RME_SRC=<main を取り出したフォルダ> を渡すと、その場所をリンクで作る。
# 別の場所でビルドした exe (例: worktree) は RME_SRC_AT=<C:\ から下の場所を / で> で合わせる。
if [ -n "${RME_SRC:-}" ] && [ -d "$RME_SRC" ]; then
  AT="$WINEPREFIX/drive_c/${RME_SRC_AT:-users/akatu/Desktop/school/RM_Engine}"
  mkdir -p "$(dirname "$AT")"
  ln -sfn "$RME_SRC" "$AT"
  log "ソースの場所をリンクした: $RME_SRC → C:/${RME_SRC_AT:-users/akatu/Desktop/school/RM_Engine}"
fi

# エンジンの書体は Yu Gothic UI (Windows の游ゴシック)。Linux に無いので、Wine の代わりの書体探しで
# 日本語は出ても英数字と「…」が出なかった (2026-12-20 に特定)。Noto Sans CJK JP に置き換える。
wine reg add 'HKCU\Software\Wine\Fonts\Replacements' /v "Yu Gothic UI" /t REG_SZ /d "Noto Sans CJK JP" /f >/dev/null 2>&1 \
  && log "書体の置き換え: Yu Gothic UI → Noto Sans CJK JP"
wineserver -w

# ---- 5. 計算テスト (RMTests.exe): 描画を使わない部分が Wine で通るか
log "RMTests.exe を実行（最大 15 分）"
( cd "$BIN" && WINEDEBUG=-all timeout 900 wine ./RMTests.exe ) >"$OUT/rmtests.txt" 2>&1
log "RMTests 終了コード: $?（rmtests.txt の末尾を見る）"
tail -n 5 "$OUT/rmtests.txt" | sed 's/^/    /' | tee -a "$OUT/steps.log"

# ---- 6. エディター (RM_Engine.exe) を起動してスクショ
log "RM_Engine.exe を起動"
# ウィンドウマネージャーの無い Xvfb ではクリックが届かないので、Wine の仮想デスクトップの中で動かす。
( cd "$BIN" && WINEDEBUG=err+all,fixme-all wine explorer /desktop=rme,1920x1080 ./RM_Engine.exe ) >"$OUT/rm_engine_wine.log" 2>&1 &
APP_PID=$!
for t in 10 30 60 120; do
  sleep $(( t - ${prev:-0} )); prev=$t
  import -window root "$OUT/shot_${t}s.png" 2>/dev/null
  alive="dead"; kill -0 "$APP_PID" 2>/dev/null && alive="alive"
  log "${t}s: プロセス=$alive, スクショ shot_${t}s.png"
  [ "$alive" = "dead" ] && break
done
xdotool search --onlyvisible --name . 2>/dev/null | while read -r w; do
  echo "$w $(xdotool getwindowname "$w" 2>/dev/null) $(xdotool getwindowgeometry "$w" 2>/dev/null | tr '\n' ' ')"
done > "$OUT/windows.txt"
log "ウィンドウ一覧 → windows.txt ($(wc -l < "$OUT/windows.txt") 個)"
grep -iE "err:|exception|unimplemented|d3d|d2d|dwrite" "$OUT/rm_engine_wine.log" | sort | uniq -c | sort -rn | head -n 40 > "$OUT/errors_summary.txt"
log "エラーの要約 → errors_summary.txt"
log "終わり（RM_Engine はまだ動いている場合あり: pid $APP_PID）"
