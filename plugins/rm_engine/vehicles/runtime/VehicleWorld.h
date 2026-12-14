#pragma once
// 乗り物 - 再生しているシーンの乗り物: 部品「乗り物」から Jolt の VehicleConstraint を作る (Jolt の型はこの .cpp の外に
// 見せない)。再生中のシーン 1 つにつき 1 つで、シーン自身が持つ (Scene::PlayState: 物理の世界と同じ)。
//
//   固定の刻みごと、物理の前 (システム「乗り物」order -1):
//     1 部品の通りに乗り物を作る / 作り直す (値が変わった・物理が物体を作り直した) / 消す。物体は物理のもの (JoltAccess):
//       拘束は物理が物体と一緒に外す。重心を下げる (Jolt の OffsetCenterOfMassShape で物体の形を包む)
//     2 運転の入力 (部品の forward ...) を Jolt に渡す (走っている向きと逆に押すとブレーキ: PedalsFor)
//   物理の後 (システム「乗り物 (後)」order 1):
//     3 今の様子 (回転数・ギア・速さ・地面に着いたタイヤ) を部品に書き、タイヤの「見た目」の物を動かす

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cstddef>
#include <memory>

namespace rm::vehicles {

class VehicleWorld {
public:
    VehicleWorld();
    ~VehicleWorld();
    VehicleWorld(const VehicleWorld&) = delete;
    VehicleWorld& operator=(const VehicleWorld&) = delete;

    // 1 と 2 (物理の前)。`dt`: 固定の刻みの秒数。
    void BeforeStep(game_production::Scene& scene, float dt);
    // 3 (物理の後)。
    void AfterStep(game_production::Scene& scene);

    // いま物理の中にある乗り物の数 (テスト・デバッグ用)。
    size_t Count() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

// 再生中のシーンの乗り物 (最初に呼んだ時に作る) / あれば (null: 無い)。
VehicleWorld& VehicleWorldOf(game_production::Scene& scene);
VehicleWorld* FindVehicleWorldOf(game_production::Scene& scene);

// システム「乗り物」(Fixed、物理の前) と「乗り物 (後)」(Fixed、物理の後)。
void RunVehiclesBefore(game_production::SystemContext& ctx);
void RunVehiclesAfter(game_production::SystemContext& ctx);

}  // namespace rm::vehicles
