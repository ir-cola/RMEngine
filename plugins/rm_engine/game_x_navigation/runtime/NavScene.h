#pragma once
// ゲーム制作 × ナビゲーション - シーンからナビの物を読む (純粋: ファイルも描画もない。tests/TestNavigation.cpp)。
//
//   Volumes        部品「ナビメッシュ」のある物と、そのワールドの範囲 (箱を Transform で置き、囲むワールドの軸の箱)
//   CollectInput   範囲の焼く物: 口 source の形 → ナビの形・エリアの決まり → 焼く入力 (NavInput)
//   Fingerprint    形の指紋: 焼いたときと違えば「古い」
//
// 焼く物にしない物: 切ってある物 (自分か親)・動く物 (口 source の moves。自分か親)・ナビの形が「入れない」。

#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/Query.h"
#include "rm_engine/navigation/runtime/SideNav.h"

#include <bitset>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "rm_engine/space2d/runtime/Transform2D.h"

namespace rm::game_x_navigation {

// 2D の決まり (1 か所): 平面の (x, y) はナビの (x, 0, y)。焼く・道を探す・群れは 3D と同じ物を使う。
inline Vec3 ToNav(Vec2 p) { return {p.x, 0.f, p.y}; }
inline Vec2 FromNav(Vec3 p) { return {p.x, p.z}; }
// 2D の物: Transform 2D を持ち、3D の Transform を持たない。
bool IsFlat(const game_production::SceneEntity& e);
// Transform 2D の (平面の) ワールド行列を、平面がナビの X / Z になる 4x4 にする / その逆。
space3d::Mat4 Lift(const space2d::Mat3& m);
space2d::Mat3 Unlift(const space3d::Mat4& m);

// 3D の物は Transform、2D の物は Transform 2D を親子でたどったワールド行列 (2D は Lift した物)。
Worlds WorldsOf(const game_production::Scene& scene);

// 型。`id` が無い (消した) ときは最初の型 (型が 1 つも無いときは null)。
const NavAgentType* FindAgentType(const NavSettings& s, std::string_view id);
const NavAreaKind* FindAreaKind(const NavSettings& s, int id);
// 焼くときの体の形 (細かさから箱の大きさ)。
navigation::NavAgent AgentOf(const NavAgentType& t);
// エリアの種類の番号 (文字: "0"・"3") -> 焼く番号 (NavTypes.h: 0 = ふつう -> 63、1 .. 62 はそのまま)。読めない: ふつう。
uint8_t AreaCodeOf(std::string_view areaId);
int AreaIdOfCode(uint8_t code);  // 逆 (ふつう -> 0)
// 道を探すときの費用と、通れないエリア (番号ごと)。
navigation::NavFilter FilterOf(const NavSettings& s);
std::bitset<64> BlockedOf(const NavSettings& s);
// 新しい型・エリアの番号 (今のどれとも違う。エリアは 1 .. 62、無ければ 0)。
int NewAgentTypeId(const NavSettings& s);
int NewAreaKindId(const NavSettings& s);
// シーンビューに焼いたナビメッシュの面を塗るか (「ナビ」タブの「シーンビューで面を塗る」。ナビ × 3D の描き手が読む)。
bool FillInSceneView();
void SetFillInSceneView(bool on);
// エリアの種類の、決まった順の色 (足したときの最初の色)。
Color AreaKindColor(size_t n);

struct NavVolume {
    int entity = 0;
    std::string name;
    bool active = true;  // 自分も親も有効
    // 部品の値。2D の範囲 (ナビメッシュ 2D) は同じ意味の欄だけを写す (agentType・colliders・baked・autoBake)。
    NavMeshVolume volume;
    navigation::NavBounds bounds;  // ワールド
    bool flat = false;             // 2D (ナビメッシュ 2D)
    bool side = false;             // 横から見るナビ (「ナビ」タブだけが一覧に混ぜる)
    bool tiles = true;             // 2D: タイルを壁にする
};
// 横から見るナビの範囲。
struct SideVolume {
    int entity = 0;
    std::string name;
    bool active = true;
    NavSideVolume comp;
    Vec2 min{0, 0}, max{0, 0};  // 平面の長方形
};
std::vector<SideVolume> SideVolumes(const game_production::Scene& scene, const Worlds& worlds);
// 足場の網を作る材料 (固いもの・すり抜け床)。`sources` は 2D の口 source。
navigation::SideInput SideInputOf(const game_production::Scene& scene, const Worlds& worlds, const SideVolume& v,
                                  std::span<const NavSourceInfo* const> sources, const game_production::AssetAccess* assets);
// 部品「はしご (ナビ)」の長方形 (平面)。`world`: エンティティのワールド行列 (WorldsOf)。
std::vector<Vec2> LadderOutline(const NavLadder& l, const space3d::Mat4& world);
navigation::SideParams SideParamsOf(const SideVolume& v, const NavSettings& settings);
// 形の指紋 (作り直すか)。
uint64_t SideFingerprint(const game_production::Scene& scene, const Worlds& worlds, const SideVolume& v, const NavSettings& settings,
                         std::span<const NavSourceInfo* const> sources, const game_production::AssetAccess* assets);

// 焼く設定 (「ナビ」タブもゲームの中の焼き直しも同じ物で焼く)。
navigation::BakeOptions BakeOptionsOf(const NavVolume& v, const NavAgentType& type);
std::vector<NavVolume> Volumes(const game_production::Scene& scene, const Worlds& worlds);
std::optional<NavVolume> FindVolume(const game_production::Scene& scene, const Worlds& worlds, int entity);

// 焼く物を集める。`sources` は口 source に差し出されたもの (ボリュームの欄で切ってある物は飛ばす)。
// `stop` が立ったら false。`held`: 口ごとの hold の写し (sources と同じ並び。HoldSources)。空: hold を今ここで呼ぶ
// (同じスレッドで集めるとき。作業スレッドで集めるなら、先に UI スレッドで HoldSources を作って渡す)。
bool CollectInput(const game_production::Scene& scene, const Worlds& worlds, const NavVolume& volume, std::span<const NavSourceInfo* const> sources,
                  const game_production::AssetAccess* assets, std::stop_token stop, navigation::NavInput& out,
                  std::span<const std::shared_ptr<const void>> held = {});
// 口ごとの hold の写し (UI スレッドで。hold の無い口は null)。
std::vector<std::shared_ptr<const void>> HoldSources(const game_production::Scene& scene, std::span<const NavSourceInfo* const> sources,
                                                     const game_production::AssetAccess* assets);

// 形の指紋 (体の形・範囲・焼く物の部品とその位置・ナビの形とエリアの部品)。
uint64_t Fingerprint(const game_production::Scene& scene, const Worlds& worlds, const NavVolume& volume, const NavAgentType& type,
                     std::span<const NavSourceInfo* const> sources, const game_production::AssetAccess* assets);

// 形 (モデル自身の点と三角形) をワールドへ置いて `out` に足す (口 source が使う)。鏡写しの行列 (負の大きさ) は
// 表が裏返るので、三角形の向きも戻す。
void AddMeshTo(NavShape& out, std::span<const Vec3> local, std::span<const uint32_t> indices, const space3d::Mat4& world);

// 部品「ナビのエリア」の柱 (ワールド: 真上から見た形と高さの範囲)。`flat`: 2D の物 (長方形 / 円 / 多角形)。形が作れない: nullopt。
std::optional<navigation::NavAreaVolume> AreaVolumeOf(const NavArea& a, const space3d::Mat4& world, bool flat = false);
// 部品「ナビのエリア」の、エンティティから見た点 (2D は (x, y)、3D は (x, z))。多角形で点が 3 より少ないと「大きさ」の長方形。
std::vector<Vec2> AreaPoints(const NavArea& a, bool flat);
// 焼くときの体の形 (2D の範囲は高さ・段差を平らな地図向けに)。
navigation::NavAgent AgentFor(const NavAgentType& t, bool flat);
// 部品「つなぎの線」(切ってある物は除く。「使える」は見ない)。id はエンティティの id。
std::vector<navigation::NavLinkInput> LinksOf(const game_production::Scene& scene, const Worlds& worlds);

// 指紋に部品を足す (口 source の fingerprint が使う): エンティティの番号・ワールド行列・部品の値 (保存する形の JSON)。
// `ignore`: 形に関わらないキー (メッシュの「色」など。ゲームの中で変えても焼き直しは要らない)。
void HashComponent(navigation::Hasher& h, const game_production::SceneEntity& e, const game_production::Component& c, const Worlds& worlds,
                   std::span<const std::string_view> ignore = {});

}  // namespace rm::game_x_navigation
