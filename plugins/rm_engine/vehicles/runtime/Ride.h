#pragma once
// 乗り物 - 乗る・降りる (2026-12-11、段階 ④。設計 docs/NEXT_DESIGN.md 13-6)。
//
//   乗る    乗る人を乗り物の子にして「座席の位置」に置く (乗り物と一緒に動き、座席に見える)。乗っている間、乗る人の
//           体の部品 (物理のキャラクター・剛体・コライダー) を値ごと預かって外し (乗り物の当たりと押し合わないように)、
//           スクリプトの「enabled」の欄 (簡易移動の「入力で動かす」など) をオフにする
//   降りる  乗る前の親へ戻して「降りる位置」に立たせ (乗り物の向きを向く・傾きは無し)、預かった部品と欄を元に戻す
//
// スクリプトは頼むだけ (Vehicle::wantDriver / wantLeave: rm::Vehicle::Board / Leave)。部品を外すのはスクリプトが
// 動いている間を避けて、システム「乗り降り」(Frame) がフレームの初めに行う (RunRides)。

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

namespace rm::vehicles {

// 今すぐ乗せる (`rider` を乗り物 `vehicle` の座席へ)。false: 乗れない (無い・もう誰か乗っている・乗る人が乗り物
// 自身かその中の物・乗る人がほかの乗り物に乗っている・Transform が無い)。
bool Board(game_production::Scene& scene, int vehicle, int rider);
// 今すぐ降ろす。降りた人を返す (0: 誰も乗っていなかった)。
int Leave(game_production::Scene& scene, int vehicle);
// `rider` が乗っている (か、乗せてと頼んだ) 乗り物。0: 無い。
int VehicleOfRider(const game_production::Scene& scene, int rider);
// `from` (ワールド) から乗り物の中心まで `reach` m 以内で、一番近い、誰も乗っていない乗り物。0: 無い。
int NearestFreeVehicle(const game_production::Scene& scene, Vec3 from, float reach);

// システム「乗り降り」(Frame): 頼まれた乗り降りを行う。乗った人が消えた / ほかへ動かされた乗り物は、空にする。
void RunRides(game_production::SystemContext& ctx);

}  // namespace rm::vehicles
