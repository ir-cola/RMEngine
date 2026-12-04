#pragma once
// ゲーム制作 × 3D - 絵の仕上げ (ポストエフェクト。docs/POST_EFFECTS.md): シーンの設定「仕上げ」
// (game_production::SceneSettingInfo - シーン、つまり 階層 の一番上の行を選ぶとインスペクターに出る) と、
// カメラの部品の「仕上げを上書きする」(Camera::ownFinish) の中身。3D 空間のレンダラーが、場面を描いた後に
// 絵全体にかける (RenderFrame::post。space3d/runtime/PostEffects.h)。
//
//   シーンビュー (編集用のカメラ)  シーンの仕上げ (上の帯の「仕上げ」で切れる)
//   ゲームビュー・書き出したゲーム  そのカメラが上書きしていればカメラの、でなければシーンの (FinishOf)
//
// 純粋 - tests/TestPostEffects.cpp でテストする。

#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/PostMath.h"

#include <optional>

namespace rm::game_production {
class Scene;
}

namespace rm::game_x_3d {

struct Camera;

RM_ENUM(Label="トーンマップ")
enum class FinishTone {
    RM_ITEM(Label="なし (明るすぎる所は白く切れる)") None,
    RM_ITEM(Label="ニュートラル (色はそのまま。明るい所だけ丸める)") Neutral,
    RM_ITEM(Label="ACES (映画風。暗めで濃い)") Aces,
};

RM_STRUCT(Label="自動露出")
struct FinishAutoExposure {
    RM_PROPERTY(Edit, Label="使う", Tooltip="絵の平均の明るさを見て、目が慣れるように全体の明るさを合わせます。「露出 (EV)」はその結果に足す補正になります")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="一番暗くする (EV)", Tooltip="明るい所で、ここまで暗くしてよい", Min=-16, Max=16, Step=0.5, ShowIf="enabled") float minEv = -4.f;
    RM_PROPERTY(Edit, Label="一番明るくする (EV)", Tooltip="暗い所で、ここまで明るくしてよい", Min=-16, Max=16, Step=0.5, ShowIf="enabled") float maxEv = 4.f;
    RM_PROPERTY(Edit, Label="暗さに慣れる速さ", Tooltip="暗い所へ入ったとき、見えてくる速さ (1 秒あたり。大きいほど速い)", Min=0, Max=50, Step=0.1, ShowIf="enabled") float darkSpeed = 1.f;
    RM_PROPERTY(Edit, Label="まぶしさに慣れる速さ", Tooltip="明るい所へ出たとき、まぶしさが引く速さ (1 秒あたり)", Min=0, Max=50, Step=0.1, ShowIf="enabled") float brightSpeed = 3.f;
};

RM_STRUCT(Label="ブルーム")
struct FinishBloom {
    RM_PROPERTY(Edit, Label="使う", Tooltip="とても明るい所 (太陽・光る物・火花) の光を、まわりへにじませます")
    bool enabled = true;
    RM_PROPERTY(Edit, Label="強さ", Tooltip="にじんだ光を足す量。0 で足さない", Min=0, Max=4, Step=0.05, ShowIf="enabled") float intensity = 0.3f;
    RM_PROPERTY(Edit, Label="しきい値", Tooltip="露出を掛けた後の明るさがこれを超えた所がにじみます (1 = 白。下げると、ふつうの明るさの物もにじむ)", Min=0, Max=10, Step=0.05, ShowIf="enabled") float threshold = 1.f;
    RM_PROPERTY(Edit, Label="しきい値のやわらかさ", Tooltip="0: しきい値でくっきり分ける / 1: しきい値の少し下から少しずつにじむ", Min=0, Max=1, Step=0.05, ShowIf="enabled") float knee = 0.5f;
    RM_PROPERTY(Edit, Label="広がり", Tooltip="0: 明るい物のすぐ近くだけ / 1: 遠くまで大きくにじむ", Min=0, Max=1, Step=0.05, ShowIf="enabled") float scatter = 0.7f;
    RM_PROPERTY(Edit, Label="色", Tooltip="にじむ光に掛ける色 (白: そのままの色)", Min=0, Max=1, ShowIf="enabled") Color tint{1, 1, 1, 1};
};

RM_STRUCT(Label="仕上げ")
struct Finish {
    RM_PROPERTY(Edit, Label="使う", Tooltip="外すと、露出 0・トーンマップなし (明るすぎる所は白く切れる) で描きます")
    bool enabled = true;
    RM_PROPERTY(Edit, Label="トーンマップ", Tooltip="1 より明るい所 (太陽・光る物・雷) をどう丸めるか。ニュートラル: 選んだ色がそのまま出る / ACES: 映画のような暗めで濃い絵 / なし: 白く切れる", ShowIf="enabled")
    FinishTone tone = FinishTone::Neutral;
    RM_PROPERTY(Edit, Label="露出 (EV)", Tooltip="絵の明るさ。1 上げると 2 倍、1 下げると半分", Min=-10, Max=10, Step=0.1, ShowIf="enabled") float exposure = 0.f;
    RM_PROPERTY(Edit, Label="自動露出", ShowIf="enabled") FinishAutoExposure autoExposure;
    RM_PROPERTY(Edit, Label="ブルーム", ShowIf="enabled") FinishBloom bloom;
};

// レンダラーに渡す数 (RenderFrame::post)。使わない (enabled でない): nullopt。
std::optional<space3d::PostSettings> PostSettingsOf(const Finish& finish);
// このカメラで見る仕上げ: カメラが上書きしていればカメラの、でなければシーンのもの (無ければ null)。
// camera が null (シーンビュー自身のカメラ): シーンのもの。
const Finish* FinishOf(const Camera* camera, const game_production::Scene& scene);

}  // namespace rm::game_x_3d
