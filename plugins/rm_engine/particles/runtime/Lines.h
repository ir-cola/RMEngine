#pragma once
// パーティクル - 線 (稲妻・ビーム) の形 (2026-12-10)。純粋な計算: tests/TestParticles.cpp でテストする。
//
//   CastRay      線が物 (粒と同じコライダーの形: 球・箱・カプセル・平面) に当たる所。CPU で計算する
//                (線は 1 本ずつなので GPU は要らない。結果はサブエミッター「親の線が当たっている所」も使う)
//   MakeBolt     稲妻の折れ線: 真ん中をずらして半分に分けるのをくり返す (中点変位法) + 幹から出る枝
//   AppendRibbon 折れ線を、カメラに向いた帯の三角形にする (つなぎ目は前後の向きの平均: 重ならない)
//
// 描くのは EffectPlayer (ParticlePlayer.cpp の線のシェーダー)。

#include "base/Math.h"
#include "rm_engine/particles/runtime/ParticleEffect.h"
#include "rm_engine/particles/runtime/ParticleShader.h"

#include <cstdint>
#include <span>
#include <vector>

namespace rm::particles {

struct RayHit {
    bool hit = false;
    float distance = 0;   // 始まりから当たった所まで (m)
    Vec3 normal{0, 1, 0};  // 当たった面の外向き
};
// `from` から `dir` (長さ 1) の向きへ `length` までで最初に当たる形。始まりが中にある形
// (ビームを撃つキャラクター自身のコライダー) は無視する。
RayHit CastRay(std::span<const CollisionShape> shapes, Vec3 from, Vec3 dir, float length);

// 線のエミッターの始まりと終わり。
struct LineEnds {
    Vec3 from, to;
    bool hit = false;      // 物に当たって止まった (to が当たった所)
    Vec3 normal{0, 1, 0};  // 当たった面の外向き
};
// `world`: エミッターの列優先の 4x4。`target`: 目標の所 (null: 無い - 線の終わりが「目標」でも向きと長さ)。
// `shapes`: 当たる形 (エミッターの「物に当たると止まる」が切ってあれば使わない)。
LineEnds AimLine(const ParticleEmitter& e, const float world[16], const Vec3* target, std::span<const CollisionShape> shapes);
// 当たった所に置く子のエミッターの行列 (列優先): Y が面の外向き、場所が当たった所。
void HitFrame(Vec3 point, Vec3 normal, float out[16]);

struct LinePath {
    std::vector<Vec3> points;
    float width = 1;     // 始まりの太さの倍率 (線の太さに掛ける)
    float endWidth = 1;  // 終わりの太さの倍率
    float alpha = 1;
};

struct BoltSettings {
    float jagged = 0.12f;  // 横へずれる大きさ (長さに対する割合)
    int detail = 5;        // 半分に分ける回数 (1 .. 8)
    int branches = 3;      // 枝の数 (0 .. 32)
};
// a から b への稲妻: [0] が幹 (2^detail 本の折れ線、両端は a と b)、[1..] が枝 (幹の途中から、細く短く)。
// 同じ `seed` なら同じ形。
std::vector<LinePath> MakeBolt(Vec3 a, Vec3 b, const BoltSettings& s, uint32_t seed);

// 線のシェーダーが読む頂点 (24 バイト)。
struct LineVertex {
    float position[3];
    float across;  // 帯の横: -1 .. 1 (0 が真ん中)
    float along;   // 線の始まり 0 .. 終わり 1
    float alpha;
};
// `line` を、カメラ (`eye`) に向いた帯にして `out` に足す (区間ごとに三角形 2 つ = 頂点 6 つ)。
// `width`: 帯の太さ (m。LinePath の倍率を掛ける)。点が 2 つ未満なら何も足さない。
void AppendRibbon(const LinePath& line, float width, Vec3 eye, std::vector<LineVertex>& out);

}  // namespace rm::particles
