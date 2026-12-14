#pragma once
// 3D 空間 - 動きの純粋な計算 (docs/POST_EFFECTS.md 14 章): 速度の絵 (各ピクセルが前のフレームから画面の上でどれだけ動いたか)、
// TAA (時間方向のギザギザ取り)、物ごとの動きのブレ。レンダラー (Renderer3D.cpp) と仕上げのシェーダー (PostEffects.cpp の HLSL)
// が使う。HLSL の同じ式は、ここの CPU の式と合わせる (tests/TestMotion.cpp が性質を確かめる)。
//
//   揺らし       TAA のときは射影を毎フレーム 1 ピクセルより小さくずらして描く (Halton (2, 3) の 8 点)。前の絵と混ぜると、
//                ふちが何か所も見た平均になる (細かく描いたのと同じ)
//   前の置き場所 物ごとの番号 (MeshDraw::motionId) で、前のフレームの置き場所と骨の行列を覚える (MotionMemory)。番号の無い物・
//                初めて出た物は動いていない物として扱う (速度はカメラの動きだけ)
//   TAA の混ぜ方 前の絵を、まわり 3 x 3 の今の色の範囲 (YCoCg。明るい点は丸めてから) に収め (近い色に収める: ゴーストを消す)、
//                速く動いた所ほど今の絵を多く混ぜる (速度で捨てる)

#include "base/Math.h"
#include "rm_engine/space3d/runtime/Skeleton.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace rm::space3d {

// TAA の揺らしの点の数 (この数のフレームで 1 周)。
inline constexpr uint32_t kJitterCount = 8;
// フレーム `frame` の揺らし (ピクセル。x 右・y 下。-0.5 .. 0.5)。Halton (2, 3) の 1 .. kJitterCount 番目から 0.5 を引いたもの。
Vec2 TaaJitter(uint32_t frame);
// 射影 `projection` (目 -> クリップ) を、絵 (width x height) の上で `pixels` (x 右・y 下) だけずらしたもの。透視でも平行でもよい。
// 深度 (z) と w は変わらない (同じ深度の絵のまま、絵の場所だけが動く)。
Mat4 JitterProjection(const Mat4& projection, Vec2 pixels, uint32_t width, uint32_t height);

// 前のフレームの物の置き場所と骨の行列 (速度の絵: 物の動き)。レンダラーごとに 1 つ (画面分けの 2P・映す絵は別々に覚える)。
class MotionMemory {
public:
    struct Before {
        Mat4 world;
        std::vector<BoneMatrix> bones;  // 空: 骨なし (または休みの姿勢)
    };
    // 前のフレームの `id` の物 (無い: 初めて出た - 動いていない物として描く)。
    const Before* Find(uint64_t id) const;
    // 今のフレームの `id` の物を覚える (同じフレームに 2 度: 後のもの)。
    void Remember(uint64_t id, const Mat4& world, std::span<const BoneMatrix> bones);
    // 今のフレームのものを「前」にする。このフレームに出なかった物は忘れる。
    void NextFrame();
    void Forget();
    size_t Size() const { return before_.size(); }

private:
    std::unordered_map<uint64_t, Before> before_, now_;
};
// 前のフレームから動いたか (置き場所か骨の行列が 1 つでも違う)。
bool Moved(const MotionMemory::Before& before, const Mat4& world, std::span<const BoneMatrix> bones);

// 速度の絵の「書いていない」印 (速度の x がこれより大きい: その点はカメラの動きだけ)。シェーダーの kNoVelocity と同じ。
inline constexpr float kNoVelocity = 2048.f;

// TAA: 今の絵を混ぜる割合 (残りは前の絵)。止まっている所 kTaaStill、速さ (ピクセル / フレーム) が kTaaFastPixels 以上で kTaaMoving。
inline constexpr float kTaaStill = 0.1f;
inline constexpr float kTaaMoving = 0.35f;
inline constexpr float kTaaFastPixels = 8.f;
float TaaCurrentWeight(float speedPixels);
// 色 (線形の光) を YCoCg へ / から (TAA が範囲を取る空間: 明るさと色を分ける)。
Vec3 ToYCoCg(Vec3 c);
Vec3 FromYCoCg(Vec3 c);
// TAA の前に明るい点を丸める (c / (1 + 明るさ)) / 戻す。1 つの明るい点が何フレームも残らない。
Vec3 TaaCompress(Vec3 c);
Vec3 TaaExpand(Vec3 c);
// 前の絵の色 `history` を、真ん中 `center` ・半分の幅 `extent` の箱へ、真ん中へ向かう線の上で収める (箱の中: そのまま)。
Vec3 ClipToBox(Vec3 history, Vec3 center, Vec3 extent);

// 物ごとの動きのブレ: 速度の絵をまとめる四角の一辺 (ピクセル) と、その数 (絵の幅か高さから)。
inline constexpr uint32_t kMotionTile = 16;
uint32_t MotionTiles(uint32_t size);

}  // namespace rm::space3d
