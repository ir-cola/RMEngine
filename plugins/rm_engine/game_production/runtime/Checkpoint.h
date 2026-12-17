#pragma once
// チェックポイント (2026-12-18。設計 docs/NEXT_DESIGN.md 19-2): 通ったらそこが「戻る場所」になり、やられたら
// rm::Checkpoint::Respawn(プレイヤー) で戻す。書き出したゲームでも動く。
//
//   部品「チェックポイント」(Checkpoint): 箱の大きさ・通る物のタグ・順番・向きも戻す・自動でセーブ・スロット・やられたときの世界
//   当たりは物理を使わない: 通る物 (そのタグの有効な物) の位置が、チェックポイントの箱 (大きさ × 物の大きさ。物の向きに回る。
//     真ん中は物の位置) の外から中へ入ったフレームで「通った」。2D は x y だけを見る。
//   戻る場所はシーンを切り替えても残る (サービス「チェックポイント」が持つ。■・ゲームの終わりで消える)。
//   順番: 戻る場所より小さい順番のチェックポイントは、通っても戻る場所にならない (前に戻っても上書きしない)。同じなら後に通った方。
//   戻す: 位置はチェックポイントの物の位置 (世界で)、回転は「向きも戻す」ならチェックポイントの回転、大きさはそのまま。
//     別のシーンのチェックポイントなら、そのシーンに切り替えてから置く。速さは戻さない (スクリプトで rm::SetVelocity など)。
//   やられたときの世界:
//     戻さない (既定): 物を置くだけ (敵や物はそのまま)
//     通った時に戻す: 通ったときにグローバル変数と世界 (rm::Save::WriteWorld と同じ物) をメモリーに覚え、Respawn でそれを読み直し
//       (シーンを読み直して当てる = rm::Save::ReadWorld と同じ道) てから置く。自動でセーブがオフでも覚える (ファイルには書かない)
//   自動でセーブ (既定オフ): 通ったとき rm::Save::WriteWorld(スロット) と同じ物をファイルに書く
//   イベント: "CheckpointReached" をチェックポイントと通った物へ (number = 順番、text = チェックポイントの名前、entity = 通った物)、
//     "Respawned" を戻した物へ (同じ number / text、entity = チェックポイント)
//   スクリプト: 部分 RM_PART_CHECKPOINT (RM.h の rm::Checkpoint::Respawn / Reached / Current / Clear)
//   ★ 戻る場所はセーブのファイルには入らない (ゲームを終えて続きから始めたときは、また通るまで無い)。

#include "base/Json.h"
#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace rm::game_production {

RM_ENUM(Label="やられたときの世界")
enum class CheckpointWorld {
    RM_ITEM(Label="戻さない") Keep,
    RM_ITEM(Label="通った時に戻す") Restore,
};

RM_STRUCT(Label="チェックポイント")
struct Checkpoint {
    RM_PROPERTY(Edit, Label="箱の大きさ", Tooltip="通ったと見る箱の大きさ (物の大きさを掛けます。真ん中は物の位置)。2D は x y だけを使います")
    Vec3 size{2, 2, 2};
    RM_PROPERTY(Edit, Label="通る物のタグ", Tooltip="このタグの物が箱に入ったら通ったことにします (物の欄の「タグ」)")
    std::string tag = "Player";
    RM_PROPERTY(Edit, Label="順番", Tooltip="今の戻る場所より小さい順番のチェックポイントは、通っても戻る場所になりません (前に戻っても上書きしない)。同じ順番なら後に通った方")
    int order = 0;
    RM_PROPERTY(Edit, Label="向きも戻す", Tooltip="戻すとき、物の回転をこのチェックポイントの回転にします。オフ: 位置だけ")
    bool face = true;
    RM_PROPERTY(Edit, Label="自動でセーブ", Tooltip="通ったとき、スロットに世界のセーブ (rm::Save::WriteWorld と同じ物) を書きます")
    bool autoSave = false;
    RM_PROPERTY(Edit, Label="スロット", Tooltip="自動でセーブのスロットの名前 (英字・数字・_・-)")
    std::string slot = "checkpoint";
    RM_PROPERTY(Edit, Label="やられたときの世界", Tooltip="戻さない: 物を置くだけ。通った時に戻す: 通ったときのグローバル変数と世界 (「セーブする」を付けた物) を読み直してから置きます")
    CheckpointWorld world = CheckpointWorld::Keep;
};

inline constexpr char kCheckpointServiceName[] = "rm_engine.game_production.checkpoint";

// --- 純粋な計算 -------------------------------------------------------------------------------------
// 通ったと見る箱: 真ん中・向き (右・上・前。長さ 1)・半分の大きさ。
struct CheckpointBox {
    Vec3 center{0, 0, 0};
    Vec3 axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    Vec3 half{1, 1, 1};
};
// 物の居場所 (位置と向き) と大きさ、欄の大きさから箱を作る。turnZ: 2D の回転 (度。3D は 0: 向きは pose にある)。
CheckpointBox MakeCheckpointBox(const Pose& pose, Vec3 scale, Vec3 size, float turnZ = 0);
bool InsideCheckpointBox(const CheckpointBox& box, Vec3 point);
// 戻す形: 位置はチェックポイントの所、回転は face ならチェックポイントの回転 (でなければ今のまま)、大きさは今のまま。
GhostPose RespawnPose(const GhostPose& checkpoint, const GhostPose& now, bool face);
// 戻る場所にするか: まだ無い・別のチェックポイントで順番が今のもの以上。
bool CheckpointTakes(bool hasCurrent, bool sameAsCurrent, int currentOrder, int order);
// エンティティ `entity` の箱 (その物の空間の PlaceInfo で)。物の位置の部品が無いときは nullopt。space: "3d" / "2d"。
std::optional<CheckpointBox> CheckpointBoxOf(const RuntimeRegistry& registry, const Scene& scene, int entity, Vec3 size,
                                             std::string* space = nullptr);

// --- 遊んでいる間 -----------------------------------------------------------------------------------
// 今の戻る場所。
struct CheckpointReached {
    int scene = -1;    // world.sceneNames での位置 (-1: 一覧に無いシーン)
    int entity = 0;    // チェックポイントの id (そのシーンの)
    std::string name;  // チェックポイントの物の名前
    int order = 0;
    GhostPose pose;    // チェックポイントの世界での形
    bool face = true;
    bool restore = false;
    json::Value saved;  // restore: 通った時のグローバル変数と世界 (セーブの文書の形)
};

// 1 回の Play の戻る場所 (サービス「チェックポイント」が持つ。テストは直に使う)。
class CheckpointState {
public:
    // 1 フレーム (スクリプトとシステムの後): シーンを切り替えた後の置き直し (Respawn が頼んだもの)、それから通る物が入った
    // チェックポイントを戻る場所にする (イベント・覚える・自動でセーブ)。world.scene は `scene` にして使う。
    void Frame(Scene& scene, ScriptWorld& world);
    void SceneSwitched();
    // `entity` を戻る場所へ。別のシーン・世界を戻すときはシーンを頼み、切り替えた後の Frame で置く。できない: false (理由はコンソールに)。
    bool Respawn(ScriptWorld& world, int entity);
    void Clear();
    const std::optional<CheckpointReached>& Current() const { return current_; }
    // 今のシーンの戻る場所のチェックポイントの id (無い・別のシーン: 0)。
    int CurrentEntity(const ScriptWorld& world) const;

private:
    void Reach(Scene& scene, ScriptWorld& world, int checkpoint, const Checkpoint& c, int by);
    bool Place(Scene& scene, ScriptWorld& world, int entity);

    std::optional<CheckpointReached> current_;
    std::set<std::pair<int, int>> inside_;  // (チェックポイント, 通る物): 前のフレームに中にいた組
    struct Pending {
        int entity = 0;
        std::string tag;  // その id が無いときは、このタグの最初の物
    };
    std::optional<Pending> pending_;
    bool switched_ = false;
};

std::unique_ptr<PlayService> CreateCheckpointService(const PlayHost& host);
// Play のサービスの中の戻る場所 (無い: null。テストのワールドなど)。
CheckpointState* CheckpointStateOf(const ScriptWorld& world);

// スクリプトの表 (RM_PART_CHECKPOINT。ctx は ScriptWorld)。
const ScriptApiPart& ScriptCheckpointPart();

}  // namespace rm::game_production
