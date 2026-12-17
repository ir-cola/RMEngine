#pragma once
// ゲームの AI - 部品 (データだけ。設計 docs/GAME_AI.md 3 章)。
//
//   目と耳 (AiSenses)   気づくタグの物を見る (距離・角度・物に隠れる) と、音 (rm::AI::MakeNoise) を聞く。気づいた相手と
//                       最後に見た所を黒板に書く。3D の物も 2D の物 (Transform 2D) も。初めて見つけたら仲間に知らせる (A3)
//   AI (AiBrain)        ルール (.rmai) が状態を決め、状態の動き (見回り・追う・探す・攻撃・逃げる …) でナビの動く者を動かす

#include "base/Ref.h"
#include "core/reflect/Reflect.h"

#include <string>
#include <vector>

namespace rm::game_ai {

RM_ENUM(Label="2D の前")
enum class Facing2D {
    RM_ITEM(Label="自動") Auto,
    RM_ITEM(Label="動いた向き") Moved,
    RM_ITEM(Label="左右だけ (横から見る)") Sideways,
    RM_ITEM(Label="回転 (右が前)") Rotation,
};

// 群れ (A3): 初めて相手を見つけたときの、仲間への知らせ方。
RM_ENUM(Label="知らせ方")
enum class AiCall {
    RM_ITEM(Label="しない") None,
    RM_ITEM(Label="知らせる") Tell,
    RM_ITEM(Label="声を出す") Shout,
    RM_ITEM(Label="両方") Both,
};

RM_STRUCT(Label="目と耳")
struct AiSenses {
    RM_PROPERTY(Edit, Label="気づくタグ", Tooltip="このタグの物を見て・聞いて、相手にします (エンティティの「タグ」)。いくつでも")
    std::vector<std::string> tags{"Player"};
    RM_PROPERTY(Edit, Label="チーム", Tooltip="仲間の分け方。同じチームの AI に知らせます (群れ)") std::string team = "敵";
    RM_PROPERTY(Edit, Label="見える距離", Tooltip="これより遠い物は見えません (3D: m。2D: Transform 2D と同じ単位)", Min=0, Max=100000, Step=0.5, Decimals=1)
    float sightRange = 15.f;
    RM_PROPERTY(Edit, Label="見失う距離", Tooltip="見えた相手は、これより遠くへ行くまで見え続けます (見える距離より大きく: 境目で見えたり見えなかったりしない)", Min=0, Max=100000, Step=0.5, Decimals=1)
    float loseRange = 18.f;
    RM_PROPERTY(Edit, Label="視界の角度 (度)", Tooltip="前を真ん中に、全体の角度。360: まわり全部", Min=0, Max=360, Step=5, Decimals=0) float sightAngle = 90.f;
    RM_PROPERTY(Edit, Label="目の高さ", Tooltip="足元 (物の位置) から目まで。3D と、横から見る 2D で使います", Min=-1000, Max=1000, Step=0.1, Decimals=2)
    float eyeHeight = 1.6f;
    RM_PROPERTY(Edit, Label="相手を見る高さ", Tooltip="相手の足元 (物の位置) から、見る所まで。3D と、横から見る 2D で使います", Min=-1000, Max=1000, Step=0.1, Decimals=2)
    float lookHeight = 1.0f;
    RM_PROPERTY(Edit, Label="物に隠れると見えない", Tooltip="目から相手まで光線を撃ち、ほかの物 (コライダー) に当たったら見えません。切ると壁の向こうも見えます")
    bool occlusion = true;
    RM_PROPERTY(Edit, Label="聞こえる距離", Tooltip="大きさ 1 の音 (rm::AI::MakeNoise) が聞こえる距離。音は壁を越えて届きます。0: 聞かない", Min=0, Max=100000, Step=0.5, Decimals=1)
    float hearingRange = 10.f;
    RM_PROPERTY(Edit, Label="覚えている時間 (秒)", Tooltip="見失った・聞いた後、これだけたつと忘れます (「気づいている」が切れる)", Min=0, Max=3600, Step=0.5, Decimals=1)
    float memory = 5.f;
    RM_PROPERTY(Edit, Label="見る間隔 (秒)", Tooltip="光線を撃って確かめる間隔 (AI ごとに少しずらします)。小さいほど早く気づきますが重くなります。0: 毎刻み", Min=0, Max=10, Step=0.05, Decimals=2)
    float interval = 0.1f;
    RM_PROPERTY(Edit, Label="知らせ方", Tooltip="相手を初めて見つけた (見た・相手の音を聞いた) とき、仲間に。知らせる: 「知らせる距離」の中の同じチームの AI の黒板へ直に (壁を越える。受けた AI は「知らされた」)。声を出す: 自分の所で音を出す (それぞれの聞こえる距離の中の AI が聞いて、ここへ来る)。両方 / しない")
    AiCall call = AiCall::Tell;
    RM_PROPERTY(Edit, Label="知らせる距離", Tooltip="知らせる: この距離の中の、同じチームの AI に (スクリプトの rm::AI::Alert も)", Min=0, Max=100000, Step=0.5, Decimals=1)
    float alertRange = 12.f;
    RM_PROPERTY(Edit, Label="2D の前", Tooltip="2D の物の前の向き。自動: 横から見る動く者は左右だけ、ほかは動いた向き / 回転: Transform 2D の回転で右 (+X) が前")
    Facing2D facing2D = Facing2D::Auto;
    RM_PROPERTY(Edit, Label="シーンビューに線", Tooltip="視界の扇・聞こえる円・見つけた相手への線をシーンビューに出します (ゲームには出ません)") bool lines = true;
};

// 部品「AI」(docs/GAME_AI.md 3 章): ルール (.rmai) が状態を決め、状態の動きでナビの動く者を動かす。気づくには「目と耳」も付ける。
RM_STRUCT(Label="AI")
struct AiBrain {
    RM_PROPERTY(Edit, Label="ルール", Tooltip="状態とルールのファイル (.rmai。タブ「AI」で作る・変える)。何体もの AI で使い回せます", AssetKind=".rmai")
    AssetRef rules;
    RM_PROPERTY(Edit, Label="見回る道", Tooltip="見回りの状態で、この物の部品「道」の点を順に歩きます (線の道は端で引き返し、輪と円は回る。点の「止まる (秒)」だけ待つ)。空: 始めにいた所のまわりをうろうろ")
    EntityRef patrol;
    RM_PROPERTY(Edit, Label="うろうろの半径", Tooltip="見回る道が無いとき、始めにいた所からこの半径の中の、ナビで歩ける点へ歩きます", Min=0, Max=100000, Step=0.5, Decimals=1)
    float wanderRadius = 8.f;
    RM_PROPERTY(Edit, Label="うろうろの待ち (秒)", Tooltip="うろうろで点に着いてから、次の点へ歩き出すまで", Min=0, Max=3600, Step=0.1, Decimals=1)
    float wanderWait = 2.f;
};

}  // namespace rm::game_ai
