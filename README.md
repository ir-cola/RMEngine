# wine-test（実験用ブランチ）

RM_Engine を **Linux + Wine**（Claude のクラウド環境・GPU なし）で動かせるか確かめるための実験用ブランチ。
`main` とは履歴を共有しない（orphan）。実験が終わったら消してよい。

- `bin/` … Windows でビルドした Release の実行に要るものだけ（RM_Engine.exe, RMTests.exe, Help, Lang, Plugins, Sdk）。
  pdb / lib / GameKit（ゲーム書き出し用）は入れていない。
- `wine/run_wine_test.sh` … Wine と仮想画面 (Xvfb) を入れ、RMTests と RM_Engine を動かしてスクショとログを `wine/out/` に出す。

```bash
bash wine/run_wine_test.sh
```
