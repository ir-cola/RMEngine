#pragma once
// ゲーム制作 × ナビゲーション - Play の間のナビの世界 (設計 docs/NAVIGATION.md 5-3・9 章)。Play しているシーンが持つ
// (Scene::PlayState "rm_engine.game_x_navigation.world": Play のコピーと一緒に捨てる。物理の世界と同じ)。
//
//   システム「ナビ」(固定の刻み・order -10: スクリプトの Tick の後、物理の前):
//     1 最初だけ: 部品「ナビメッシュ」の焼いた物 (.rmnav) を読む (エディター: ファイル / 書き出したゲーム: .rmpak の中)。
//       ナビメッシュごとに群れ (NavCrowd) を 1 つ
//     2 エリアの費用と通れないエリア (シーンの設定 + スクリプトが変えた物)
//     3 部品「ナビの動く者」: 今の位置を Transform から読む (スクリプトや物理が動かした分: 動いていたら置き直す)・
//       頼まれた行き先・速さ
//     4 群れを進める (道を探す: 分けて探す・角へ向かう・面の上を進む・よける) → 動かす: 口 mover の持ち主がいれば
//       その道で (ルートモーション: 位置も向きも書かない / キャラクター: 速さを渡し、向きだけ回す)。いなければ Transform に書く
//     5 着いた (残りが「止まる距離」より短い) → 止まって、スクリプトへイベント NavArrived
//
// 動かす人は 1 人だけ (口 mover の order の小さい持ち主。いなければナビが Transform を)。ほかの誰かが動かす物は、毎刻み
// その位置へ群れの者を移す (通路は保つ)。純粋 (描画もファイルの書き込みもない)。tests/TestNavigation.cpp でテストする。

#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/navigation/runtime/Crowd.h"
#include "rm_engine/navigation/runtime/GridPath.h"
#include "rm_engine/navigation/runtime/SideNav.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::game_x_navigation {

inline constexpr char kNavArrivedEvent[] = "NavArrived";
inline constexpr char kNavJumpEvent[] = "NavJump";  // 横の動く者が跳ぶ (number 0) / 落ちる (1) / すり抜け床から降りる (2) 始め
inline constexpr char kNavClimbEvent[] = "NavClimb";  // 横の動く者がはしごをつかむ (number 1) / 離す (0)
inline constexpr char kNavSlideEvent[] = "NavSlide";  // 横の動く者が急な坂を滑り始める (number 1) / 滑り終わる (0)
inline constexpr char kNavRideEvent[] = "NavRide";    // 横の動く者が動く床に乗る (number 1) / 降りる (0)
// 横の動く者の一歩 (跳ぶ・落ちる・降りる) の NavJump の number。
constexpr double SideJumpNumber(navigation::SideMove m) {
    return m == navigation::SideMove::Fall ? 1.0 : m == navigation::SideMove::Drop ? 2.0 : 0.0;
}
inline constexpr char kNavLinkEvent[] = "NavLink";  // 「スクリプトにまかせる」つなぎの線の始めに来た (text: 線の名前・entity: 線)

// つなぎの線を渡る 1 回 (跳ぶ: 放物線の高さを足す)。
struct LinkCrossing {
    uint32_t link = 0;
    Vec3 from{0, 0, 0}, to{0, 0, 0};
    float seconds = 0, duration = 0.5f, height = 0;
};
// 跳ぶ線の上の高さ (t: 0 .. 1)。始めと終わりで 0、真ん中で `height`。
inline float JumpLift(float height, float t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return 4.f * height * t * (1.f - t);
}

// 動く者を群れに置けなかったときの知らせ (2026-12-07: ゲームの中で焼き直す前の空のメッシュで「外にいます」と
// 出ていた。空のうちは外かどうか分からない)。
enum class OffMeshNote {
    Wait,        // 黙って待つ (ゲームの中で焼き直す: 焼けたら置き直す)
    NoMesh,      // 歩くナビメッシュが無い
    NotBaked,    // ナビメッシュに歩ける面がまだ無い
    OffOrFull,   // 外か、動く者の上限を超えた
    Off,         // 外にいる
};
inline OffMeshNote OffMeshNoteOf(bool hasMesh, bool meshEmpty, bool runtimeBake, bool hasCrowd, int agents) {
    if (!hasMesh) return OffMeshNote::NoMesh;
    if (meshEmpty) return runtimeBake ? OffMeshNote::Wait : OffMeshNote::NotBaked;
    if (agents >= 1 && hasCrowd) return OffMeshNote::OffOrFull;
    return OffMeshNote::Off;
}

class CrowdWorker;  // 群れを進める裏のスレッド (NavWorld.cpp)
struct RebakeJob;   // ゲームの中の焼き直し 1 つ (NavWorld.cpp)

class NavWorld {
public:
    NavWorld();
    ~NavWorld();
    NavWorld(const NavWorld&) = delete;
    NavWorld& operator=(const NavWorld&) = delete;

    struct Mesh {
        int volume = 0;  // 部品「ナビメッシュ」のエンティティ
        std::string name;
        int agentType = 0;
        navigation::NavBounds bounds;
        std::unique_ptr<navigation::NavMesh> mesh;
        std::unique_ptr<navigation::NavCrowd> crowd;
        int agents = 0;
        int obstacles = 0;  // agents のうち、よける相手の障害物 (動く者の上限とは別の枠)
        bool flat = false;  // 2D の範囲
        std::shared_ptr<const navigation::NavData> data;  // 読んだ (か焼き直した) 物: 区画の出し入れと焼き直しの元
        std::string print;                                 // `data` を焼いた形の指紋
        bool runtimeBake = false;                          // ゲームの中で焼き直す
        // ゲームの中の焼き直し: 初めの 1 回の後は、変わった所を知らせる口 (地形) を入れない指紋 (rest) で比べる。
        std::string restPrint;
        bool checked = false;
        // 変わった所を知らせる口が言った、まだ焼き直していない箱 (ワールド) / 箱で言えない変化。
        std::vector<navigation::NavBounds> dirty;
        bool dirtyAll = false, warnedPartial = false;
        float streamRadius = 0;                            // 遠い区画を捨てる半径 (0: 全部)
    };
    struct Agent {
        int mesh = -1, index = -1;  // どのナビメッシュの群れの何番 (-1: まだ / 外)
        bool hasTarget = false, stopped = false, arrived = false, pending = false;
        Vec3 target{0, 0, 0};
        float speed = -1;           // スクリプトが変えた速さ (-1: 部品のもの)
        Vec3 written{0, 0, 0};      // 前の刻みに Transform に書いた位置 (ワールド)
        navigation::AgentView view;
        float remaining = 0;
        bool warnedOff = false;
        bool warnedType = false;    // 型の合わないナビメッシュを歩いていると知らせた
        bool warnedTarget = false;  // 行けない行き先を知らせた (行ける行き先が決まるまで、また知らせない)
        const NavMoverInfo* mover = nullptr;  // 動かす道 (null: ナビが Transform を)
        const NavMoverInfo* noted = nullptr;  // 知らせた道
        float yaw = 0;                               // 体の向き (ワールドの Y の角度。度。+Z が 0)
        uint32_t nextLink = 0;      // 前の刻みで、通路の先にあったつなぎの線
        std::optional<LinkCrossing> crossing;  // 渡っている線 (跳ぶ)
        uint32_t waitingLink = 0;   // 「スクリプトにまかせる」線の始めで待っている (CompleteLink で続ける)
        bool flat = false;          // 2D の物 (ナビの (x, z) が平面の (x, y))
    };
    // 「マス目の動く者」の状態。座標はマス (グリッドの上)。
    struct GridAgent {
        int grid = 0;                                 // NavGridData::key (0: どのグリッドにも乗っていない)
        navigation::GridCell cell;                    // 今いる (出てきた) マス
        std::vector<navigation::GridCell> path;       // cell の次から目的地まで
        float progress = 0;                           // 次のマスまでの割合
        bool moving = false;                          // 予約して動いている
        bool hasTarget = false, stopped = false, arrived = false, pending = false;
        Vec2 target{0, 0};                            // 行き先 (ワールドの平面)
        float waiting = 0;                            // ふさがれて待っている秒
        Vec2 written{0, 0};
        Vec2 velocity{0, 0};
        float remaining = 0;                          // 残りの長さ (ワールド)
        float speed = -1;                             // スクリプトが変えた速さ (マス/秒。-1: 部品のもの)
        bool placed = false, warned = false;
        bool warnedTarget = false;                    // 行けない行き先を知らせた (行ける行き先が決まるまで、また知らせない)
    };
    // ナビの障害物: 止まっている時間・あけた穴・動いている間のよける相手 (群れの中の止まった者)。
    struct Obstacle {
        Vec3 last{0, 0, 0};
        float still = 0;
        bool seen = false;
        std::vector<std::pair<int, uint32_t>> holes;  // (ナビメッシュ, 穴)
        int mesh = -1, index = -1;                     // よける相手
    };

    // 「横の動く者」の状態。点は足元 (平面)。
    struct SideAgent {
        int graph = 0;                           // 範囲のエンティティ
        std::vector<navigation::SideStep> path;  // これから
        Vec2 from{0, 0};                         // 今の一歩の始め
        float time = 0, duration = 0;            // 今の一歩
        bool hasTarget = false, stopped = false, arrived = false, pending = false;
        Vec2 target{0, 0};
        Vec2 at{0, 0}, written{0, 0}, velocity{0, 0};
        float speed = -1, remaining = 0;
        bool placed = false, warned = false;
        bool warnedTarget = false;  // 行けない行き先を知らせた (行ける行き先が決まるまで、また知らせない)
        bool sliding = false;       // 急な坂を滑っている (続けて滑る一歩は速さを持ち越す)
        float slideFrom = 0, slideSpeed = 0;  // 今の滑る一歩の始めの速さ / 滑り終えた速さ
        // 動く床に乗る一歩 (18-4): 0 乗り場で待つ / 1 床の上 / 2 降りて次の点へ歩く。
        int ridePhase = 0;
        float rideX = 0;                   // 床の上の位置 (上の面の真ん中から横に)
        float rideLast = 0;                // 前の刻みの、上の面と待つ点 (降りる点) の高さの違い (速い床が通り過ぎたのを見る)
        bool rideSeen = false;             // rideLast が入っている
        std::vector<int> avoid;            // 乗らない床 (止まっていた。行き先が変わる・着くまで)
    };
    struct SideGround {
        int volume = 0;
        Vec2 min{0, 0}, max{0, 0};
        uint64_t print = 0;
        bool runtime = true;
        std::shared_ptr<const navigation::SideGraph> graph;
    };
    // システム「ナビ」の 1 刻み。
    void Step(game_production::SystemContext& ctx);
    // 焼いた物を読む (Step が最初に呼ぶ。テストは直に)。
    void Load(game_production::Scene& scene, const game_production::AssetAccess* assets);
    bool Loaded() const { return loaded_; }

    // --- スクリプトから (RMNav.h)。次の刻みで効く ---
    void SetDestination(int entity, Vec3 target);
    // マス目の動く者の行き先 (ワールドの平面の点のマスへ)。
    void SetGridDestination(int entity, Vec2 target);
    // 横の動く者の行き先 (平面の点の下の足場へ)。
    void SetSideDestination(int entity, Vec2 target);
    const SideAgent* FindSideAgent(int entity) const;
    const std::vector<SideGround>& SideGrounds() const { return grounds_; }
    void Stop(int entity);
    void Resume(int entity);
    void SetSpeed(int entity, float speed);
    // その場所へ (道を捨てて、ナビメッシュの上の一番近い点)。false: 近くにナビメッシュが無い。
    bool Warp(game_production::Scene& scene, int entity, Vec3 position);
    const Agent* FindAgent(int entity) const;
    // 裏の群れの計算を待つ (群れや区画を外から読む・変える前に。Meshes() も待つ)。
    void Sync() const;
    // ゲームの中の焼き直し: 次の刻みで、`volume` (0: 全部) の範囲を今の形で焼き直す。
    void Rebake(int volume);
    bool Rebaking() const;
    // 焼いている分を待つ (次の刻みで差し替わる。テスト用)。
    void WaitForRebakes();
    const GridAgent* FindGridAgent(int entity) const;
    // 平面の点のあるグリッド (無ければ範囲の一番近い物も無し: null)。
    const NavGridData* GridAt(Vec2 world) const;
    const std::vector<NavGridData>& Grids() const { return grids_; }
    // マス目の道 (マスの真ん中を順に。`directions` 4 / 8 / 16)。行けない: 空。グリッドを読んでいる (Step の後) こと。
    std::vector<Vec2> FindGridRoute(Vec2 from, Vec2 to, int directions) const;
    // 名前で指すエリア (無い名前: false。警告は 1 回)。
    bool SetAreaCost(const game_production::Scene& scene, std::string_view name, float cost);
    bool SetAreaOpen(const game_production::Scene& scene, std::string_view name, bool open);
    // 「スクリプトにまかせる」線を渡り終えた: 線の終わりへ移って、行き先へ続ける。false: 待っていない。
    bool CompleteLink(game_production::Scene& scene, int entity);
    // 部品「つなぎの線」の「使える」・部品「ナビのエリア」の「閉じている」を変える (Play のシーンの部品を書く)。
    static bool SetLinkEnabled(game_production::Scene& scene, int linkEntity, bool enabled);
    static bool SetAreaClosed(game_production::Scene& scene, int areaEntity, bool closed);
    const std::unordered_map<int, Obstacle>& Obstacles() const { return obstacles_; }

    // `at` を含むナビメッシュ (型 `agentType`。0: どれでも)。無ければ最初のもの (読んでいない: null)。
    Mesh* MeshAt(Vec3 at, int agentType = 0, bool flat = false);
    const std::vector<Mesh>& Meshes() const {
        Sync();
        return meshes_;
    }
    const std::unordered_map<int, Agent>& Agents() const { return agents_; }
    // 今の費用 (シーンの設定とスクリプトの変更)。
    navigation::NavFilter Filter(const NavSettings& s) const;
    std::bitset<64> Blocked(const NavSettings& s) const;

private:
    void Apply(game_production::Scene& scene);
    void ApplyDoorsAndLinks(game_production::Scene& scene, const Worlds& worlds);
    void StepObstacles(game_production::Scene& scene, const Worlds& worlds, float dt);
    void ReadGrids(game_production::SystemContext& ctx, const Worlds& worlds);
    void ReadSideGrounds(game_production::SystemContext& ctx, const Worlds& worlds);
    void StepSideAgents(game_production::SystemContext& ctx, Worlds& worlds);
    void SwapRebaked();
    void CheckRebakes(game_production::SystemContext& ctx, const Worlds& worlds);
    void Stream(game_production::Scene& scene, const Worlds& worlds);
    void WriteAgents(game_production::SystemContext& ctx, Worlds& worlds);
    void StepGridAgents(game_production::SystemContext& ctx, Worlds& worlds);
    void Place(Agent& a, int entity, Vec3 at, const navigation::AgentParams& params, const NavAgent& c, std::string_view name);

    bool loaded_ = false;
    std::vector<Mesh> meshes_;
    std::unordered_map<int, Agent> agents_;
    std::map<int, float> costs_;  // エリアの id -> 費用 (スクリプトが変えた物)
    std::map<int, bool> open_;    // エリアの id -> 通れる (スクリプトが変えた物)
    std::vector<std::string> warnedNames_;
    std::unordered_map<int, Obstacle> obstacles_;
    uint64_t doorsPrint_ = 0;  // 閉じた扉と切った線 (変わったときだけ多角形の印をかけ直す)
    std::vector<NavGridData> grids_;
    uint64_t gridsPrint_ = 0;
    bool gridsRead_ = false, gridsLogged_ = false;
    std::unordered_map<int, GridAgent> gridAgents_;
    navigation::GridReservations reservations_;
    std::vector<std::unique_ptr<RebakeJob>> rebakes_;
    std::unordered_map<const NavSourceInfo*, std::shared_ptr<void>> changeStates_;  // 口 source の changes の覚え
    std::vector<SideGround> grounds_;
    bool groundsRead_ = false;
    std::unordered_map<int, SideAgent> sideAgents_;
    std::vector<int> forced_;  // スクリプトが頼んだ焼き直し (範囲の id。0: 全部)
    float checkTimer_ = 1e9f;  // 形と区画を調べる間 (始めはすぐ)
    bool stepped_ = false;     // 群れを 1 回以上進めた (別のスレッドのときに、書く物がある)
    int maxAgents_ = 128;
    std::unique_ptr<CrowdWorker> worker_;  // (最後に: 先に止まる)
};

// マスの真ん中 (ワールドの平面) と、平面の点のマス。
Vec2 GridCellCenter(const NavGridData& g, navigation::GridCell c);
navigation::GridCell GridCellOf(const NavGridData& g, Vec2 world);

// 再生中のシーンのナビの世界 (最初に呼んだときに作る)。
NavWorld& NavWorldOf(game_production::Scene& scene);
// あればそれ (null: 無い。何も作らない)。
NavWorld* FindNavWorld(game_production::Scene& scene);

// システム「ナビ」(SystemPhase::Fixed)。
void RunNavigation(game_production::SystemContext& ctx);

// 向きを `toward` (水平の向き) へ、多くて `maxDegrees` だけ回した Y の角度 (度。+Z が 0、+X が 90)。
float TurnToward(float yawDegrees, Vec3 toward, float maxDegrees);

}  // namespace rm::game_x_navigation
