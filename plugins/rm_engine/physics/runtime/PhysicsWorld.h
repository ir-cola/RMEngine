#pragma once
// 物理 - 再生しているシーンの物理ワールド: 薄い壁の向こうの Jolt Physics (このプラグインの .cpp
// ファイルの外は、Jolt の型を見ない - 設計 NewEngineBluePrint 9-f)。再生中のシーン 1 つにつき 1 つで、
// シーン自身が持つ (Scene::PlayState: ■ で再生するコピーはそのワールドと一緒に捨てる; 切り替えた先の
// シーンは新しいものを持つ)。
//
//   固定ステップごと (システム 物理、SystemPhase::Fixed - スクリプトの Tick のあと):
//     1 部品の通りに物体を作る (作る、変わったら作り直す、エンティティ / 部品 / 有効 が無くなれば消す);
//       スクリプトが Transform を置いたなら、物体もそこへ行く。ほかのプラグインの動かない形 (口
//       static_shapes: タイルマップの区画・地形の区画の高さの格子) も、版の変わった物だけ作り直す (StaticShapes.h)
//       部品「関節」の通りに Jolt の関節 (Constraint) を作る / 保つ / 消す (物体を作った後。Joint.h)
//     2 ゲーム設定の 物理の刻み で、ゲーム設定の 重力 を使って Jolt が進む
//     3 壊れる力を超えた関節を外す (スクリプトの OnEvent に "OnJointBreak")
//     4 物体が動いた先を Transform に書き戻す (動く 物体、キャラクター)
//     5 触れた / 離れたもの: スクリプトへ HookCall (OnHit / OnTriggerEnter / OnTriggerExit)
//
// 2D の物体 (Transform 2D についた コライダー (2D)) は、平面に留まる Jolt の物体: X と Y に動き、
// Z まわりにだけ回る (Jolt の AllowedDOFs) - 2D と 3D は 1 つのワールドを共有する。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/physics/runtime/CollisionLayers.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/StaticShapes.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rm::physics {

// キネマティックの物体 (動く床) が、上に乗った物 (触れている物) をどう運ぶか。PhysicsWorld::SetKinematicCarry。
enum class KinematicCarry {
    Friction,  // 既定: 速さを持たせて動かす (MoveKinematic)。上の剛体は摩擦で、キャラクターは立っている物の速さで運ばれ、ぶつかった物は押される
    Slip,      // 速さを持たせて動かす (押す・上へ押し上げる) が、横には運ばない (摩擦とキャラクターの横の速さから、その物体の動きを除く)
    Place,     // 速さを持たせずに Transform の所へ置く (何も運ばない。横の物は押すというより押し出す)。上の物は呼んだ側が Carry で運ぶ
};

// 関節が壊れたときにスクリプトの OnEvent へ送るイベントの名前。e.number: 関節の番号 (その関節を持つ物の何番目か、0 から)。
// 関節を持つ物には e.entity = 相手 (世界なら無効)・e.text = "self"、相手の物には e.entity = 関節を持つ物・e.text = "other"。
inline constexpr const char* kJointBreakEvent = "OnJointBreak";

// ワールドの枠: 原点と 3 本の軸 (長さは問わない: 向きだけ使う)。
struct WorldFrame {
    Vec3 origin{0, 0, 0};
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // `scene` に対する `dt` 秒の固定ステップ 1 回。`hooks` / `assets` / `registry` / `events`: SystemContext と同じ (null でもよい。
    // `registry` が無いと、ほかのプラグインの動かない形 (口 static_shapes) は作らない。`events` が無いと、関節が壊れても
    // スクリプトに知らせない)。
    void Step(game_production::Scene& scene, float dt, Vec3 gravity, std::vector<game_production::HookCall>* hooks,
              const game_production::AssetAccess* assets, const RuntimeRegistry* registry = nullptr,
              std::vector<game_production::SystemEvent>* events = nullptr);

    // 当たる相手を選ぶ (CollisionLayers.h): ゲームの設定の「レイヤー」の名前と、当たらない組。Step の前に (RunPhysics が毎刻み。
    // 同じなら何もしない)。呼ばなければ全部当たる。物の「レイヤー」(EntityData::layer) は Step ごとに読む: Play 中に変えてよい。
    void SetLayers(const std::vector<std::string>& names, const CollisionLayers& layers);
    // 物 `entity` の「レイヤー」と当たるレイヤーの印 (bit n = n 番)。光線を「その物が当たる相手」だけにするとき。
    uint32_t LayersHitBy(const game_production::Scene& scene, int entity) const;

    // --- 関節 (部品「関節」: Joint.h。docs/PHYSICS_JOINTS.md) ---------------------------------------------
    // 関節は Step が物体を作った後に作る (Play の始めの 2 つの位置で)。`nth`: その物の何番目の関節か (0 から)。
    // 壊れる力を超えた関節は外し (部品の broken)、スクリプトの OnEvent に "OnJointBreak" を送る (kJointBreakEvent)。
    // いま物理の中にある関節の数 (作らなかった・壊れた関節は数えない)。
    size_t Joints() const;
    // その関節がいま物理の中にあるか (作らなかった・まだ作っていない・壊れた: false)。
    bool JointActive(int entity, int nth) const;
    // 関節を外す (部品の broken を立てる。OnJointBreak は送らない)。false: そんな関節が無い・もう外れている。
    bool BreakJoint(game_production::Scene& scene, int entity, int nth);
    // 外れたか (nullopt: そんな関節が無い)。
    static std::optional<bool> JointBroken(const game_production::Scene& scene, int entity, int nth);
    // モーターを「速さで動かす」(`value`: ヒンジは度/秒・スライダーは長さ/秒) か「目標へ動かす」(ヒンジは度・スライダーは長さ) にする。
    // 部品の値を書き換え、物理の中の関節にもすぐ効かせる。false: そんな関節が無い。
    bool SetJointMotor(game_production::Scene& scene, int entity, int nth, JointMotor how, float value);
    // ヒンジ (2D の玉の関節も) の今の角度 (度。Play の始めが 0。軸のまわりに、Transform の回転と同じ向きが +)。
    // nullopt: ヒンジでない・物理の中に無い。
    std::optional<float> JointAngle(int entity, int nth) const;
    // スライダーの今の位置 (Play の始めが 0。軸の向きが +)。nullopt: スライダーでない・物理の中に無い。
    std::optional<float> JointPosition(int entity, int nth) const;

    // --- スクリプト用 (RMPhysics.h)。まだ物体が無いエンティティには、ここで作る (Tick で作った弾に
    // すぐ速さを与えられる)。false / nullopt: 物体が無い (コライダーが無い、力に対するトリガー ...)。
    // 力と衝撃は 動く 物体にだけ働く。
    bool AddForce(game_production::Scene& scene, int entity, Vec3 force, bool impulse);
    std::optional<Vec3> Velocity(game_production::Scene& scene, int entity);
    bool SetVelocity(game_production::Scene& scene, int entity, Vec3 velocity);
    struct RayHit {
        int entity = 0;
        Vec3 point{0, 0, 0}, normal{0, 0, 0};
        float distance = 0;
        int material = -1;  // 高さの格子のマスの材質の番号 (StaticHeightGrid::materials)。ほかの形・材質の無い格子: -1
        // 材質の名前 (形を出したプラグインの StaticGeometry::materialNames。地形: 層の名前)。無い: 空。
        // (エンティティの部品のコライダーは、後で「物の性質」の名前: docs/NEXT_DESIGN.md 7 章。今は空)
        std::string materialName;
    };
    // `origin` から `direction` の向きへ、最大 `maxDistance` の距離までのレイが最初に当たるもの
    // (トリガーは除く)。キャラクターにも当たる (その物体に)。`ignoreEntity` (0 以外) のエンティティの物体には当たらない
    // (足の IK が自分のキャラクターの体に当たらないように)。`layers`: 当たるレイヤーの印 (bit n = n 番)。
    std::optional<RayHit> Raycast(Vec3 origin, Vec3 direction, float maxDistance, int ignoreEntity = 0, uint32_t layers = kAllLayers) const;
    // 半径 `radius` の球を `origin` から `direction` へ最大 `maxDistance` 動かしたとき、最初に当たるもの (トリガーと
    // `ignoreEntity` は除く)。distance: 球の中心が動けた距離 (始めから重なっていれば 0)。
    std::optional<RayHit> SphereCast(Vec3 origin, Vec3 direction, float radius, float maxDistance, int ignoreEntity = 0,
                                     uint32_t layers = kAllLayers) const;
    // 中心 `center`・半径 `radius` の球に重なる物 (エンティティの番号の順、重なりなし)。`ignoreEntity` の物は除く。`triggers`:
    // トリガーも入れる (false: 除く。Raycast と同じ)。キャラクターも入る (その体で)。
    std::vector<int> OverlapSphere(Vec3 center, float radius, int ignoreEntity = 0, bool triggers = false, uint32_t layers = kAllLayers) const;

    // --- 回る (2026-12-10)。角度は度 (回転の速さ: 度/秒、ワールドの軸のまわり)。動く剛体だけ (キャラクターは回らない) ---
    // トルク (N·m。次のステップの間かかる) / 角の力積 (`impulse`: N·m·s。すぐ効く)。
    bool AddTorque(game_production::Scene& scene, int entity, Vec3 torque, bool impulse);
    // ワールドの点 `point` に力 (N) / 力積 (`impulse`: N·s) をかける (重心からずれた所: 回りもする)。
    bool AddForceAtPoint(game_production::Scene& scene, int entity, Vec3 force, Vec3 point, bool impulse);
    // 回転の速さ (度/秒)。nullopt: 剛体が無い (キャラクターも)。
    std::optional<Vec3> AngularVelocity(game_production::Scene& scene, int entity);
    // 動かない物には効かない (false)。剛体の「回る速さの上限」で切られる。
    bool SetAngularVelocity(game_production::Scene& scene, int entity, Vec3 degreesPerSecond);
    // 眠っている (止まって、物理が動かしていない) か。nullopt: 動く剛体・キネマティックの体が無い (動かない物・キャラクター)。
    std::optional<bool> Sleeping(int entity) const;
    // 起こす (眠っていなくてもよい)。false: 動く剛体・キネマティックの体が無い (キャラクターは眠らないので true)。
    bool WakeUp(game_production::Scene& scene, int entity);

    // --- 壁の手前で止まる移動 (NEXT_DESIGN 12 章の穴 4。Transform に位置を書くのは瞬間移動のまま) ---------------------
    // 物 `entity` を、今の所から `position` (ワールド。2D の物は z を使わない) へ、その形を投げて動かす: 途中に固い物 (トリガー・
    // 自分は除く) があれば、その手前で止まる。向きと速さは変えない。形 (コライダーかキャラクター) が無い物は、そのまま置く。
    struct MoveResult {
        bool moved = false;            // false: そんな物が無い・位置を持たない (何もしない)
        std::optional<RayHit> hit;     // 止めた物 (distance: 動けた距離)。無い: `position` まで行けた
        Vec3 position{0, 0, 0};        // 動いた先 (ワールド)
    };
    MoveResult MoveTo(game_production::Scene& scene, int entity, Vec3 position);

    // キャラクター (キャラクター): `velocity` (その水平の成分) で、別の指示があるまで歩く; 地面にいる
    // 時にジャンプする; 立っている所。
    bool Move(game_production::Scene& scene, int entity, Vec3 velocity);
    bool Jump(game_production::Scene& scene, int entity, float speed);
    bool Grounded(int entity) const;
    std::optional<Vec3> GroundNormal(int entity) const;
    // 立っている物の速さ (nullopt: キャラクターでない、何にも立っていない)。
    std::optional<Vec3> GroundVelocity(int entity) const;
    // そのキャラクターにかかる重力 (その場所の重力 (重力の場・シーンの 重力) × 重力の倍率)。
    std::optional<Vec3> CharacterGravity(game_production::Scene& scene, int entity);
    // --- 重力の場 (docs/GRAVITY.md) ---
    // `position` の重力 (重力の倍率を掛ける前。場の外: シーンの重力)。`flat` true: 2D の物の重力 (2D の場だけを見る)。
    // 直近のステップの場で (まだステップしていなければ今のシーンから集める)。
    GravitySample GravityAt(game_production::Scene& scene, Vec3 position, bool flat = false);
    // 部品「重力の場」の「有効」を変える (次のステップから)。false: その物に重力の場が無い。
    bool SetGravityFieldEnabled(game_production::Scene& scene, int entity, bool enabled);
    static std::optional<bool> GravityFieldEnabled(const game_production::Scene& scene, int entity);
    // キャラクターの上の向き (長さ 1)。nullopt: キャラクターでない。
    std::optional<Vec3> CharacterUp(int entity) const;
    // キャラクターの体の大きさ (x = 半径、y = 足から頭までの高さ。部品の値に下限を掛けたもの)。nullopt: キャラクターでない。
    std::optional<Vec2> CharacterSize(game_production::Scene& scene, int entity);
    // 次のステップの縦の速さを `speed` にする (上が +。下向きも。地面に関係なく)。false: キャラクターでない。
    bool SetVerticalSpeed(game_production::Scene& scene, int entity, float speed);

    // いま物体 / キャラクターがいくつあるか (テスト、コンソール用)。
    size_t Bodies() const;
    size_t Characters() const;
    // ほかのプラグインの動かない形の物体の数 (口 static_shapes の持ち主・鍵ごとに 1 つ)。
    size_t StaticPieces() const;
    // このステップで、知らせる形 (StaticGeometry::report) に触れ始めた物。
    const std::vector<StaticContact>& StaticContacts() const;
    // 物 (剛体) を速さ `velocity` で跳ばす。キャラクターは上の速さだけ (次のステップで地面から離れる)。
    bool Launch(game_production::Scene& scene, int entity, Vec3 velocity);
    // 下に降りる (docs/ONE_WAY.md 3 章): その物 (キャラクターか剛体) は、Play の時間で kDropThroughSeconds (OneWay.h) の間、
    // すり抜けの形 (コライダーの「片側からだけ当たる」・すり抜け床のタイル) を全部通り抜ける。呼び直すと時間は始めから。
    // false: 物体もキャラクターも無い。
    bool DropThrough(game_production::Scene& scene, int entity);
    // いま下に降りている (DropThrough の時間の中) か。
    bool DroppingThrough(int entity) const;

    // --- 動く床 (ほかのプラグインが Transform で動かすキネマティックの物体: 道に沿って動く など) ---
    // その物のキネマティックの物体が、上に乗った物をどう運ぶか (既定: Friction)。次の固定ステップから。
    void SetKinematicCarry(int entity, KinematicCarry how);
    // その物の物体の上に乗っている物 (エンティティの番号の順): 物体に触れている (0.05 離れていてもよい) 動く剛体で、
    // 押し出される向きが `up` と 45 度以内のもの (トリガーは除く) と、その物体の上に立っているキャラクター。
    // その物の子孫 (親と一緒に動く) は除く。直近のステップの物体の所で調べる。
    std::vector<int> RidersOn(const game_production::Scene& scene, int entity, Vec3 up) const;
    // 物 `entity` (動く剛体かキャラクター) を、枠 `from` に貼り付いたまま `to` へ動かす: ワールドの位置は from から見た所を
    // to へ。向きは from → to の回転 (キャラクターは上 (+Y) のまわりの分だけ。2D のキャラクターは回さない)。
    // Transform を書き換える (次の固定ステップで物体がそこへ行く)。false: 位置を持たない物。
    bool Carry(game_production::Scene& scene, int entity, const WorldFrame& from, const WorldFrame& to);
    // エディターの デバッグ パネル用: 起きている (動いている: 他は眠っている) 物体、いま触れている組、
    // 直近のステップにかかった時間。
    size_t ActiveBodies() const;
    size_t TouchingPairs() const;
    double LastStepMs() const;
    // 速い物が薄い壁を抜けない (NEXT_DESIGN 12 章): 直近のステップで、回って抜けそうだった物の数と、そのステップの当たりの細かさ
    // (Jolt の collision steps。1: ふつう)。デバッグ パネル用。
    int SpinsAtRisk() const;
    int CollisionStepsUsed() const;

    struct Impl;

private:
    friend struct JoltAccess;  // ほかのプラグインが Jolt を直に使う所 (JoltAccess.h: 乗り物)

    std::unique_ptr<Impl> impl_;
};

// 再生中のシーンの物理ワールド (最初に呼んだ時に作る)。
PhysicsWorld& WorldOf(game_production::Scene& scene);
// シーンのワールドがあればそれ (再生中にステップしたもの); null: 無い (何も作らない)。
PhysicsWorld* FindWorldOf(game_production::Scene& scene);

// システム 物理 (SystemPhase::Fixed): シーンのワールドの PhysicsWorld::Step。
void RunPhysics(game_production::SystemContext& ctx);

// Jolt が当てる形の体積 (m³。描く形と同じ大きさで当たるかをテストが確かめる)。`d`: メッシュでない形 (Shapes.h の
// DimsOf。メッシュ・作れない形: 0)。アーチ: 大きさ 1 のかけらの寄せ集め (太さ・分ける数は Primitives.h の ArchParams)。
struct ShapeDims;
float ShapeVolume(const ShapeDims& d);
float ArchVolume(float thickness, int segments);

}  // namespace rm::physics
