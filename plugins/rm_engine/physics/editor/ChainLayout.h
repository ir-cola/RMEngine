#pragma once
// 「鎖を作る」の計算 (docs/PHYSICS_JOINTS.md 5 章)。純粋: 描かず、ファイルも触らない (テストは tests/TestChain.cpp)。
// 階層で選んだ 2 つの物 (A・B) の間に、輪を等間隔に並べる: それぞれの輪の場所・向き・大きさと、関節のつなぐ点。
// ダイアログ (と Undo 1 回にまとめるの) は Chain.cpp。
//
//   ChainOptions     ダイアログで決める値 (輪の数・形・太さ・関節の種類・質量)
//   ChainEndOf       選んだ物のワールドの位置 (親を含む) と、3D か 2D か
//   LayOutChain      A から B までの輪の並び
//   MakeChain        それをシーンに作る (親「鎖」の下に輪、輪の子に見た目 = 3D はメッシュ・2D はスプライト)
//
// 輪は「この物から見た」Y が A → B の向き (カプセルの高さと同じ向き)。輪 i は A から i 番目の区間を占め、
// 始めの端 (A の側) で前の輪 (輪 0 は A) と、終わりの端で次の輪とつながる。最後の輪は終わりの端で B とつながる。
// 3D の X は横 (水平で鎖に直角: ヒンジの軸)。点と軸をワールド ↔ 輪から見た値にするのは JointMath.h (1 か所)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/runtime/JointMath.h"

#include <optional>
#include <string>
#include <vector>

namespace rm::physics {

RM_ENUM(Label="輪の形")
enum class ChainLinkShape {
    RM_ITEM(Label="箱") Box,
    RM_ITEM(Label="カプセル") Capsule,
    RM_ITEM(Label="球") Sphere,
};

RM_ENUM(Label="鎖の関節")
enum class ChainJoint {
    RM_ITEM(Label="玉の関節") Ball,
    RM_ITEM(Label="ヒンジ") Hinge,
};

RM_STRUCT(Label="鎖を作る")
struct ChainOptions {
    RM_PROPERTY(Edit, Label="輪の数", Tooltip="2 つの間に等間隔に並べる輪の数", Min=1, Max=200) int count = 8;
    RM_PROPERTY(Edit, Label="輪の形", Tooltip="箱: 平たい板 (幅は太さの 4 倍。ヒンジと合わせると吊り橋) / カプセル: ふつうの鎖 / 球: 玉をつないだもの")
    ChainLinkShape shape = ChainLinkShape::Capsule;
    RM_PROPERTY(Edit, Label="輪の太さ", Tooltip="カプセル・球: 直径 / 箱: 厚さ。輪の長さは、2 つの間を輪の数で割ったもの (それより太くはなりません)", Min=0.001, Max=100000)
    float thickness = 0.2f;
    RM_PROPERTY(Edit, Label="関節の種類", Tooltip="玉の関節: どの向きにも曲がる (鎖・ロープ) / ヒンジ: 横の軸のまわりにだけ曲がる (吊り橋)")
    ChainJoint joint = ChainJoint::Ball;
    RM_PROPERTY(Edit, Label="質量 (kg)", Tooltip="輪 1 つの質量", Min=0.001, Max=1000000) float mass = 1.f;
};

// 選んだ物のいる所: ワールドの位置 (親を含む) と、平面の上 (Transform 2D) か。
struct ChainEnd {
    Vec3 position{0, 0, 0};
    bool flat = false;
};
// エンティティ `id` のワールドの位置。無い・位置を持たない (Transform も Transform 2D も無い): nullopt。
std::optional<ChainEnd> ChainEndOf(const game_production::Scene& scene, int id);
// 「鎖を作る」が使える 2 つ: どちらも位置を持ち、同じ空間 (どちらも 3D か、どちらも 2D) にいる。
bool ChainEndsUsable(const game_production::Scene& scene, int a, int b);

// 輪 1 つ。
struct ChainLink {
    Vec3 position{0, 0, 0};  // ワールドの中心
    Vec3 rotation{0, 0, 0};  // 3D: Transform の回転 (度)。2D: z だけ (Transform 2D の回転、反時計回りが +)
    JointFrame frame;        // ワールドの枠 (大きさ 1: y が鎖の向き)
    Vec3 startAnchor{0, 0, 0};  // この輪から見た、前の輪 (輪 0 は A) とつなぐ点
    Vec3 endAnchor{0, 0, 0};    // この輪から見た、次の輪 (最後の輪は B) とつなぐ点
};

struct ChainLayout {
    bool flat = false;
    Vec3 center{0, 0, 0};  // A と B の真ん中 (まとめる親「鎖」の位置)
    float length = 0;      // 輪 1 つの長さ (A から B までを輪の数で割ったもの)
    // 形 (輪から見た大きさ。拡大率は 1)。
    Vec3 boxSize{1, 1, 1};     // 箱: 3D は (幅 = 太さ x 4, 長さ, 厚さ = 太さ)、2D は (厚さ, 長さ)
    float radius = 0.5f;       // カプセル・球 (太さの半分。長さの半分まで)
    float capsuleHeight = 1;   // カプセルの端から端まで (= 長さ)
    Vec3 axis{0, 1, 0};        // 輪から見た関節の軸。ヒンジ: 3D は X (横)、2D は Z (奥行き)。玉の関節: Y (鎖の向き)
    std::vector<ChainLink> links;
};
// `a` から `b` まで (ワールド) の輪の並び。`flat`: 平面の上 (z は 0 にする)。2 つが同じ所: nullopt。
std::optional<ChainLayout> LayOutChain(Vec3 a, Vec3 b, bool flat, const ChainOptions& options);

// 鎖をシーンに作る (呼ぶ側の Undo の 1 件の中で): 選んだ 2 つ、エンティティ `a` から `b` まで。一番上の末尾に親
// `chainName` (2 つの真ん中) を作り、その下に輪 `linkName 1`、`linkName 2` ... (Transform か Transform 2D・剛体・
// コライダーかコライダー (2D)・関節)。輪 0 の関節は A へ、最後の輪はもう 1 つの関節で B へ (剛体を持たない端: 世界に
// 留める)。作った親の id (作れない - 位置を持たない・3D と 2D・同じ所・シーンが関節を 2 つ持たせない: 0、シーンは変えない)。
int MakeChain(game_production::Scene& scene, int a, int b, const ChainOptions& options, const std::string& chainName, const std::string& linkName,
              const std::string& lookName);

}  // namespace rm::physics
