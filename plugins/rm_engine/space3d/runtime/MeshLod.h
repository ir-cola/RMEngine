#pragma once
// 3D 空間 - 自動の LOD (遠くのモデルを粗くする。docs/LOD.md) の純粋な計算。tests/TestMeshLod.cpp でテストする。
//
//   段を作る      space3d/editor/MeshSimplify.h (meshoptimizer。エディターだけ: 作った段は書き出しで .rmmesh に焼く)
//   段を持つ      MeshData::lods (Mesh.h の MeshLod: 段 0 と同じ頂点を指す三角形の別の並び)
//   段を選ぶ      SelectLod: 画面での大きさ (Renderer::MeshScreenSizes と同じ物差し) x 全体の細かさ
//   切り替え      LodFade: 2 つの段を網目 (ディザ) で 0.2 秒かけて混ぜる。DitherValue がシェーダーに渡す値・DitherKeeps がその読み方
//   影            ShadowLod: 絵より 1 つ粗い段 (影の地図は小さいので見分けがつかない)

#include "rm_engine/space3d/runtime/Mesh.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rm::asset {
struct ModelImport;  // (core/asset/ImportSettings.h。レンダラーが読むこのヘッダーには入れない)
}

namespace rm::space3d {

inline constexpr int kMaxLods = 3;                 // 段 1..3 (段 0 はもとの形)
inline constexpr size_t kLodMinTriangles = 500;    // これより三角形の少ないモデルには作らない (箱などはそのまま)
inline constexpr float kLodFadeSeconds = 0.2f;     // 段を混ぜる時間
inline constexpr float kLodBiasMin = 0.25f, kLodBiasMax = 4.f;  // 全体の細かさ (RenderFrame::lodBias) の幅

// 取り込みの設定 (.meta の ModelImport の lod*) の中身。
struct LodOptions {
    bool on = true;
    int levels = 3;                                // 1..kMaxLods
    std::array<float, kMaxLods> ratio{0.5f, 0.25f, 0.12f};    // 段ごとの三角形の割合 (段 0 に対して)
    std::array<float, kMaxLods> screen{0.5f, 0.25f, 0.1f};    // 段ごとの切り替える画面の大きさ
    float cull = 0;                                // これより小さいと描かない (0: 消さない)
};
LodOptions LodOptionsOf(const asset::ModelImport& imp);

// 段が形に合う: どの段も部品の数が段 0 と同じ・番号が頂点の中・部品が indices の中・段は kMaxLods まで。
bool LodsValid(const MeshData& mesh);
// 三角形の数 (段 0: lod = 0。無い段: 0)。
size_t LodTriangles(const MeshData& mesh, int lod);

// 段の画面の大きさを設定のものにする (自分で作った段 `_LOD1` にも、焼いた後で設定を変えたときにも)。段が `levels` より多ければ削る。
void ApplyLodScreens(MeshData& mesh, const LodOptions& o);

// 画面の大きさ `size` (0..1) で描く段: 0 = もとの形・1.. = MeshLod の段。-1: 小さすぎて描かない (cull)。
// `screens[k]` は段 k + 1 の切り替える大きさ (大きい順)。`bias`: 全体の細かさ (1: そのまま。2: 2 倍近くまで細かい段)。
// `current`: 今の段 (-2: 無い)。細かい段へ戻るのは境目より kLodHysteresis だけ大きくなってから (境目でちらちら混ぜ続けない)。
inline constexpr float kLodHysteresis = 1.1f;
int SelectLod(float size, std::span<const float> screens, float bias, float cull = 0, int current = -2);
// 影に使う段 (絵の段 `lod` より 1 つ粗い。段が `count` 個 (段 0 を除く) まで)。
inline int ShadowLod(int lod, int count) { return lod < 0 ? -1 : lod < count ? lod + 1 : count; }

// 1 つの物の段の切り替え (物ごとに覚える。Renderer が motionId ごとに持つ)。
struct LodFade {
    int shown = -2;  // 今の段 (-1: 描かない。-2: まだ決まっていない - 最初のフレームは混ぜずにすぐその段)
    int from = -2;   // 混ぜている前の段 (-2: 混ぜていない)
    float t = 1;     // 混ぜ具合 0..1 (1: 終わり)
    bool Fading() const { return from != -2 && t < 1; }
};
// 1 フレーム進める: `target` が今の段と違えば混ぜ始める (混ぜている途中で前の段へ戻るときは、そこから逆に混ぜる)。
void StepLodFade(LodFade& f, int target, float dt, float seconds = kLodFadeSeconds);

// シェーダーに渡す網目の値 (物の数値 things の normalWorld の 1 列目の w。RendererShaders.cpp の LodDither)。
//   0: 網目なし (全部描く)。incoming (新しい段): 網目の値 d < t の所だけ描く。outgoing (前の段): d >= t の所だけ。
//   2 つ合わせるとどのピクセルもちょうど 1 回描かれる (穴も二重も無い)。
float DitherValue(bool incoming, float t);
// その値の物が網目の値 `d` (0..1。4 x 4 のバイエル行列: DitherAt) の所を描くか (シェーダーと同じ式)。
bool DitherKeeps(float value, float d);
// ピクセル (x, y) の網目の値 (4 x 4 のバイエル行列。(i + 0.5) / 16)。シェーダーの LodDither と同じ表。
float DitherAt(uint32_t x, uint32_t y);

// キャッシュ (エディターの <project>/Cache/Meshes) の鍵: 段 0 の形 (頂点・三角形・部品) と設定と作り方の版から。
// どれかが変われば変わる (もとのファイル・.meta の大きさや向きが変わると頂点が変わる)。
inline constexpr uint32_t kLodBuildVersion = 1;  // 作り方を変えたら上げる (前のキャッシュは作り直す)
uint64_t LodCacheKey(const MeshData& mesh, const LodOptions& o);

}  // namespace rm::space3d
