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

#include "base/Ref.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/space3d/runtime/PostMath.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>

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

RM_STRUCT(Label="被写界深度")
struct FinishDof {
    RM_PROPERTY(Edit, Label="使う", Tooltip="カメラのピントの外 (遠く・近く) をぼかします")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="ピントの距離 (m)", Tooltip="カメラからこの距離の物がくっきり見えます", Min=0, Max=100000, Step=0.1, ShowIf="enabled") float focusDistance = 10.f;
    RM_PROPERTY(Edit, Label="ピントの合う幅 (m)", Tooltip="ピントの距離を真ん中に、この幅の中はぼけません", Min=0, Max=100000, Step=0.1, ShowIf="enabled") float focusRange = 3.f;
    RM_PROPERTY(Edit, Label="ぼけの強さ", Tooltip="一番ぼけた所のぼけの大きさ (1: 画面の高さの 1%)", Min=0, Max=6, Step=0.05, ShowIf="enabled") float strength = 1.f;
    RM_PROPERTY(Edit, Label="手前もぼかす", Tooltip="外すと、ピントより奥だけをぼかします", ShowIf="enabled") bool nearBlur = true;
};

RM_STRUCT(Label="動きのブレ")
struct FinishMotionBlur {
    RM_PROPERTY(Edit, Label="使う", Tooltip="速く動く物や、カメラを速く動かしたり回したりしたとき、動く向きに絵がブレます")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="強さ", Tooltip="1: 1/60 秒のあいだに動いた分だけブレる (フレームの速さによらない)", Min=0, Max=4, Step=0.05, ShowIf="enabled") float strength = 0.5f;
    RM_PROPERTY(Edit, Label="一番長いブレ (%)", Tooltip="ブレの長さの上限 (画面の高さに対する %)", Min=0, Max=25, Step=0.5, ShowIf="enabled") float maxLength = 4.f;
    RM_PROPERTY(Edit, Label="カメラの動きでもブレる", Tooltip="切ると、動く物だけがブレます (カメラを回しても背景はブレない)", ShowIf="enabled") bool cameraMotion = true;
};

RM_ENUM(Label="ギザギザ取り")
enum class FinishAntiAlias {
    RM_ITEM(Label="なし") None,
    RM_ITEM(Label="MSAA 4x (物のふちがきれい)") Msaa,
    RM_ITEM(Label="MSAA 4x + FXAA (細い光や模様のふちも)") MsaaFxaa,
    RM_ITEM(Label="FXAA だけ (軽い。少しぼやける)") Fxaa,
    RM_ITEM(Label="TAA (前のフレームと混ぜる。細い線や模様もちらつかない)") Taa,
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

RM_STRUCT(Label="色の調整")
struct FinishColor {
    RM_PROPERTY(Edit, Label="色温度", Tooltip="- で青っぽく冷たい色、+ で黄色っぽく暖かい色 (夕方など)", Min=-100, Max=100, Step=1) float temperature = 0.f;
    RM_PROPERTY(Edit, Label="色かぶり", Tooltip="- で緑っぽく、+ で赤紫っぽく", Min=-100, Max=100, Step=1) float tint = 0.f;
    RM_PROPERTY(Edit, Label="コントラスト", Tooltip="明るい所と暗い所の差。1 でそのまま、大きいほどくっきり", Min=0, Max=2, Step=0.01) float contrast = 1.f;
    RM_PROPERTY(Edit, Label="彩度", Tooltip="色の濃さ。0 で白黒、1 でそのまま、2 で倍", Min=0, Max=2, Step=0.01) float saturation = 1.f;
    RM_PROPERTY(Edit, Label="色を掛ける", Tooltip="絵全体に掛ける色 (白: そのまま)", Min=0, Max=1) Color filter{1, 1, 1, 1};
    RM_PROPERTY(Edit, Label="色の表 (LUT)", Tooltip="色を置き換える表のファイル (.cube。3D の表)。写真や動画の編集ソフトで作ったものが使えます。トーンマップの後の画面の色に掛けます", AssetKind=".cube") AssetRef lut;
    RM_PROPERTY(Edit, Label="色の表の強さ", Tooltip="0: 元の色 / 1: 表の色", Min=0, Max=1, Step=0.05) float lutAmount = 1.f;
};

RM_STRUCT(Label="ビネット")
struct FinishVignette {
    RM_PROPERTY(Edit, Label="強さ", Tooltip="画面の端を暗く (下の色に) します。0 でなし", Min=0, Max=1, Step=0.05) float intensity = 0.f;
    RM_PROPERTY(Edit, Label="やわらかさ", Tooltip="0: 端だけ / 1: 真ん中からなだらかに", Min=0, Max=1, Step=0.05) float softness = 0.5f;
    RM_PROPERTY(Edit, Label="色", Tooltip="端に寄せる色 (ふつうは黒)", Min=0, Max=1) Color color{0, 0, 0, 1};
};

RM_STRUCT(Label="すき間の影 (AO)")
struct FinishAo {
    RM_PROPERTY(Edit, Label="使う", Tooltip="物のすき間・角・足元を暗くします (光の当たっている所は暗くならない)。物の深度を先にもう 1 回描くので、少し重くなります")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="強さ", Tooltip="暗くする量。1 がふつう、大きいほど濃い", Min=0, Max=4, Step=0.05, ShowIf="enabled") float intensity = 1.f;
    RM_PROPERTY(Edit, Label="半径 (m)", Tooltip="どこまで離れた物を「すき間」として見るか。小さいと細かい角だけ、大きいと物のまわりが広く暗くなる", Min=0.05, Max=5, Step=0.05, ShowIf="enabled") float radius = 0.5f;
};

RM_STRUCT(Label="仕上げ")
struct Finish {
    RM_PROPERTY(Edit, Label="使う", Tooltip="外すと、露出 0・トーンマップなし (明るすぎる所は白く切れる) で描きます")
    bool enabled = true;
    RM_PROPERTY(Edit, Label="トーンマップ", Tooltip="1 より明るい所 (太陽・光る物・雷) をどう丸めるか。ニュートラル: 選んだ色がそのまま出る / ACES: 映画のような暗めで濃い絵 / なし: 白く切れる。アニメ塗りの物があるときはニュートラルを勧めます (ACES は赤が橙へ寄るなど色が変わる)", ShowIf="enabled")
    FinishTone tone = FinishTone::Neutral;
    RM_PROPERTY(Edit, Label="露出 (EV)", Tooltip="絵の明るさ。1 上げると 2 倍、1 下げると半分", Min=-10, Max=10, Step=0.1, ShowIf="enabled") float exposure = 0.f;
    RM_PROPERTY(Edit, Label="自動露出", ShowIf="enabled") FinishAutoExposure autoExposure;
    RM_PROPERTY(Edit, Label="ブルーム", ShowIf="enabled") FinishBloom bloom;
    RM_PROPERTY(Edit, Label="色の調整", ShowIf="enabled") FinishColor color;
    RM_PROPERTY(Edit, Label="ビネット", ShowIf="enabled") FinishVignette vignette;
    RM_PROPERTY(Edit, Label="すき間の影 (AO)", ShowIf="enabled") FinishAo ao;
    RM_PROPERTY(Edit, Label="被写界深度", ShowIf="enabled") FinishDof depthOfField;
    RM_PROPERTY(Edit, Label="動きのブレ", ShowIf="enabled") FinishMotionBlur motionBlur;
    RM_PROPERTY(Edit, Label="ギザギザ取り", Tooltip="物のふちのギザギザを減らすやり方。MSAA: ふちを細かく描く (きれい・メモリを使う) / FXAA: 仕上げた絵のふちをなめらかにする (軽い・細い光や模様にも効くが、少しぼやける) / TAA: 毎フレーム少しずらして描き、前のフレームと混ぜる (細い線・草・模様のちらつきも消える。MSAA は使わない。速く動く所は少しぼやける)", ShowIf="enabled")
    FinishAntiAlias antiAlias = FinishAntiAlias::Msaa;
    RM_PROPERTY(Edit, Label="TAA のくっきり", Tooltip="TAA は前のフレームと混ぜるので少しやわらかくなります。その分ふちを立てる強さ (0: そのまま)", Min=0, Max=1, Step=0.05, ShowIf="enabled&antiAlias=Taa")
    float taaSharpness = 0.25f;
    // 2026-12-14 (docs/POST_EFFECTS.md 14 章)。
    RM_PROPERTY(Edit, Label="速度の絵を見る (確かめ用)", Tooltip="仕上げの代わりに、各点が前のフレームからどれだけ動いたかを色で見せます (止まっている所は灰色、右へ動く所は赤く、下へ動く所は緑に)。TAA と動きのブレが使う絵です", ShowIf="enabled")
    bool showVelocity = false;
};

// レンダラーに渡す数 (RenderFrame::post)。使わない (enabled でない): nullopt。色の表 (lut) は入れない
// (ファイルを読むのは LutReader。呼ぶ側が PostSettings::lut に入れる)。
std::optional<space3d::PostSettings> PostSettingsOf(const Finish& finish);

// 色の表 (.cube) を読んで覚える。絵の持ち主ごとに 1 つ。テキストが変わったときだけ読み直す。
// 読めない・無いとき: null (ログに 1 度だけ知らせる)。
class LutReader {
public:
    struct Sources {
        std::function<std::optional<std::string>(const AssetRef&)> text;  // ファイルの中身。無いとき nullopt
        std::function<std::string(const AssetRef&)> name;                 // メッセージ用の名前
        double readEvery = 0.25;  // 読み直す間隔 (秒。テキストエディターの編集が出る)。< 0: 1 度だけ
        double now = 0;           // 秒 (readEvery 用)
    };
    std::shared_ptr<const space3d::CubeLut> Read(const AssetRef& ref, const Sources& sources);

private:
    std::string guid_;
    double readAt_ = -1e9;
    std::optional<std::string> text_;
    std::shared_ptr<const space3d::CubeLut> lut_;
    std::unordered_set<std::string> told_;
};
// このカメラで見る仕上げ: カメラが上書きしていればカメラの、でなければシーンのもの (無ければ null)。
// camera が null (シーンビュー自身のカメラ): シーンのもの。
const Finish* FinishOf(const Camera* camera, const game_production::Scene& scene);

}  // namespace rm::game_x_3d
