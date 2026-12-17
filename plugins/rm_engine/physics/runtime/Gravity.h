#pragma once
// 物理 - 重力の場 (docs/GRAVITY.md): ある場所の重力の向きと強さを 1 か所で決める (憲法 2)。剛体・キャラクター・スクリプト・
// 簡易カメラ (スクリプトの GravityAt を通して) が、どれもこの GravityAt を使う。純粋 (I/O も描画もしない)。tests/TestGravity.cpp。
//
//   GravitySourcesOf   シーンから、有効な「重力の場」をワールドに置いたものを集める (切ってある物・位置の無い物は除く)
//                        2D (Transform 2D) の物に付いた場は flat: 2D の物だけに効く (平面の中。範囲の球は円、箱は四角)。
//                        3D の場は 3D の物だけ。物理の世界は 2 つに分けて GravityAt に渡す
//   GravityAt          場の一覧と点 → 重力 (m/s²)。場の範囲の外: シーンの重力のまま
//                        範囲の中の場が 1 つでもあると、シーンの重力は消える (TestEngine の「引き寄せ」と同じ)
//                        = 「下にする」の場から 1 つ (優先度が大きい → 範囲のある → 近い) + 「引き寄せる」の場の全部
//                        同じ優先度の「下にする」は、一番近い場の「重なったときの混ぜ方」で 近い方だけ / 距離で混ぜる / 足す (G3)
//                        「境目でなめらかに」の幅の中では、その場の割合が縁で 0 になり、残りはその場が無いときの重力
//   GravityLines       場の範囲と向きの線 (シーンビュー・デバッグコンソール)
//   ReachSizeOf / DirectionOf  置いた場の範囲の大きさと「向き」のワールドの向き (パーティクルの GPU に渡す値。G4c)
//
// ★ 憲法 2 の例外 (ユーザーの決定 2026-12-17): パーティクルの粒は GPU で動くので、GravityAt と同じ式を particles の
//   HLSL (ParticleShader.h の GravityFieldsHlsl) にもう 1 つ書いてある。式を変えたら両方を直す。
//   tests/TestGravityParticles.cpp が、同じ場と点で C++ と GPU の答えが同じかを確かめる (形「面」は GPU では中心の点へ)。
//
// 形「面」の一番近い面は、物理の世界 (Jolt) が持つコライダーの形に聞く: GravitySource::surface (無い: 中心の点へ)。

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace rm::physics {

// 形「面」: 点から一番近いコライダーの面。normal: 面から外へ (長さ 1)。distance: 点までの距離 (形の中: 0 以下)。
struct SurfaceHit {
    Vec3 point{0, 0, 0};
    Vec3 normal{0, 1, 0};
    float distance = 0;
};

// 1 つの場をワールドに置いたもの。
struct GravitySource {
    int entity = 0;
    GravityField field;
    Vec3 position{0, 0, 0};                     // 場の物の位置 (ワールド)
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};    // 場の物の向き (長さ 1 の 3 本の軸)
    Vec3 scale{1, 1, 1};                        // 場の物のワールドの大きさ (正の値。2D: z は x と y の小さい方)
    bool flat = false;                          // 2D の物に付いた場 (z = 0 の平面の中。2D の物だけに効く)
    // 形「面」: 点から一番近い同じ物のコライダーの面 (null・nullopt: コライダーが無い・遠すぎる → 中心の点へ)。
    std::function<std::optional<SurfaceHit>(Vec3)> surface;
};

// どの形の場から来た重力か (簡易カメラが「物の上を考えるか」を決める: 向き以外 = curved)。
enum class GravityFrom { Scene, Direction, Point, Line, Surface, Outward };
GravityFrom FromShape(GravityShape shape);
// 物の上を考える形 (点・線・面・外へ。docs/GRAVITY.md 6 章)。
inline bool Curved(GravityFrom f) { return f != GravityFrom::Scene && f != GravityFrom::Direction; }

struct GravitySample {
    Vec3 gravity{0, 0, 0};             // m/s² (重力の倍率を掛ける前)
    GravityFrom from = GravityFrom::Scene;  // 一番効いた場の形 (「下にする」を選んだならそれ、無ければ一番強い「引き寄せる」)
    int entity = 0;                    // その場の物 (シーン: 0)
};

// ワールド行列 `world` の物に付いた場 `field` を置いたもの (位置・向き・大きさは行列から。surface は空)。
GravitySource SourceOf(int entity, const GravityField& field, const space3d::Mat4& world);
GravitySource SourceOf(int entity, const GravityField& field, const space2d::Mat3& world);  // (2D: flat)
// シーンの有効な重力の場 (階層の順)。3D の物 (Transform) と 2D の物 (Transform 2D) の両方 (flat で分かる)。
std::vector<GravitySource> GravitySourcesOf(const game_production::Scene& scene);
// シーンに有効な重力の場が 1 つでもあるか (無いシーンは今までどおり Jolt の重力で落とす)。
bool HasGravityFields(const game_production::Scene& scene);

// 点 `p` が場の範囲の中か。
bool InsideReach(const GravitySource& s, Vec3 p);
// 点 `p` (範囲の中) の、範囲の縁までの一番短い距離 (外: 0 以下。どこまでも: 無限)。
float DepthInside(const GravitySource& s, Vec3 p);
// 点 `p` でこの場が効く割合 (0..1): 「境目でなめらかに」の幅の中で、縁へ向けて 1 → 0 (幅 0・どこまでも: 範囲の中は 1)。
float EdgeShare(const GravitySource& s, Vec3 p);
// 点 `p` (範囲の中) から向き `dir` (長さ 1) へ進んで範囲を出るまでの距離 (どこまでも: 無限)。
float ExitDistance(const GravitySource& s, Vec3 p, Vec3 dir);
// 1 つの場が点 `p` に掛ける重力 (範囲は見ない)。`distance`: 形の元 (中心・軸・面) からの距離 (近い物を選ぶのに使う)。
Vec3 FieldGravity(const GravitySource& s, Vec3 p, float* distance = nullptr);
// 場の一覧 `sources` の中の点 `p` の重力。範囲の中の場が無ければ `sceneGravity`。
GravitySample GravityAt(std::span<const GravitySource> sources, Vec3 p, Vec3 sceneGravity);

// 範囲の大きさ (場の物の大きさを掛けた値): radius = 球・カプセルの半径、half = 箱の半分の大きさ (カプセル: y が線の半分)。
struct GravityReachSize {
    float radius = 0;
    Vec3 half{0, 0, 0};
};
GravityReachSize ReachSizeOf(const GravitySource& s);
// 形「向き」の重力の向き (ワールド・長さ 1。決まらない: 0)。
Vec3 DirectionOf(const GravitySource& s);

// 場の範囲の線と、いくつかの点での重力の向きの矢印 (`arrows`)。
void GravityLines(const GravitySource& s, std::vector<Segment>& range, std::vector<Segment>& arrows);

}  // namespace rm::physics
