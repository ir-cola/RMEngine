#pragma once
// フォトモード (2026-12-18。設計 docs/NEXT_DESIGN.md 19-3): 時間を止め、自由なカメラで写真を撮る。3D と 2D。
//
//   ゲームの設定「フォトモード」(PhotoModeSettings。GameSettings.h): 使う (既定オフ)・開くキー (P) / パッドのボタン (セレクト)・
//     カメラが離れてよい距離 (10。0: どこまでも)・動く速さ
//   サービス「フォトモード」: 開くキーで入る (時間の倍率を 0 にし、キーボードをゲームに渡さない)・もう一度押すか Esc で出る。
//     入っている間、今のゲームのカメラを決まったキーで動かす。毎フレーム、スクリプトとシステムの後に置き直すので、カメラを追う
//     スクリプトより勝つ。出ると、カメラの位置・向き・部品 (画角・仕上げ …) と時間の倍率を入る前に戻す
//   操作 (決まったもの): 移動 WASD (2D は上下左右)・上下 Q / E・見回す 右ドラッグ (3D)・寄る ホイール・速く Shift・撮る Space・
//     UI を隠す H・戻る Esc。パッド: 左スティック・右スティック (見回す)・LB / RB (上下)・LT / RT (寄る)・左スティックの押し込み (速く)・
//     A (撮る)・Y (UI)・B (戻る)
//   見た目の値 (PhotoLook): 寄る・露出・ピント・ぼけ・コントラスト・彩度・色温度・ビネット・フィルター。空間のつなぎ (PhotoSpaceInfo)
//     が、入る前に覚えたカメラの部品に当てて書く (3D: 画角と仕上げ・2D: 見える大きさ。2D は寄るだけ)
//   撮る: ScriptWorld::photoAsked → ホストが次に描いたゲームの絵 (ゲームの画面の上の物の前) を photoFolder に PNG (PhotoCapture.h)
//   スクリプト: 部分 RM_PART_PHOTO (RM.h の rm::Photo)。イベント PhotoModeEntered / PhotoModeExited / PhotoTaken を全部の物へ

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <any>
#include <filesystem>
#include <memory>
#include <string_view>

namespace rm::game_production {

// --- 見た目の値 -------------------------------------------------------------------------------------
// 値の番号は RM_PHOTO_* (RmAbi.h) と同じ。
struct PhotoLook {
    float zoom = 1;          // 寄る (1 = そのまま。0.25〜8)
    float exposure = 0;      // 露出に足す (EV。-5〜5)
    float focus = 0;         // ピントの距離 (m。0 = 被写界深度はそのまま)
    float blur = 1;          // ぼけの強さ (0〜6)
    float contrast = 1;      // 0〜2
    float saturation = 1;    // 0〜2
    float temperature = 0;   // 色温度に足す (-100〜100)
    float vignette = 0;      // ビネットの強さ (0 = そのまま。0〜1)
    int filter = 0;          // 0 なし・1 白黒・2 セピア
    bool operator==(const PhotoLook&) const = default;
};
float PhotoLookValue(const PhotoLook& look, int which);
// 範囲に収めて書く (数でない値・知らない which: 何もしない)。
void SetPhotoLookValue(PhotoLook& look, int which, float value);

// --- 空間のつなぎが出す口 -----------------------------------------------------------------------------
// RuntimeRegistry の口: 中身は PhotoSpaceInfo (static)。ゲーム制作 × 3D / 2D が出す。
inline constexpr char kPhotoSpacePoint[] = "rm_engine.game_production.photo_space";
struct PhotoSpaceInfo {
    const char* space = "";  // PlaceInfo::space と同じ ("3d" / "2d")
    // カメラの部品の今の値を覚える (出るときに戻す)。部品が無い: 空。
    std::any (*keep)(const Scene& scene, int camera) = nullptr;
    void (*restore)(Scene& scene, int camera, const std::any& kept) = nullptr;
    // 覚えた値に `look` を当てて書く (毎フレーム。揺れ・向け続けるも止める)。
    void (*look)(Scene& scene, int camera, const std::any& kept, const PhotoLook& look) = nullptr;
    // カメラを世界の向き `forward` へ向ける (上は世界の Y)。null: 向きを変えない (2D)。
    bool (*aim)(Scene& scene, int camera, Vec3 forward) = nullptr;
    // 動く距離の単位 (2D: 見える大きさ)。null: 1 (3D は m)。
    float (*unit)(const std::any& kept) = nullptr;
};

// --- 動かす計算 (純粋) --------------------------------------------------------------------------------
// 1 フレームの操作。
struct PhotoControls {
    Vec3 move{0, 0, 0};  // 右・上・前 (-1..1)
    float yaw = 0;       // 右へ回す (度)
    float pitch = 0;     // 上を向く (度)
    float zoom = 1;      // 寄る倍率に掛ける
    bool fast = false;
    bool take = false, toggleUi = false, leave = false;
};
// 生の入力 (キーボード・マウス・パッド) から。mouse: 前のフレームからマウスが動いた量 (ゲームの画面の DIP。右ボタンを押している間だけ
// 見回す)。dt: 実際の秒。
PhotoControls ReadPhotoControls(const InputFrame& now, const InputFrame& before, Vec2 mouse, float dt);
// 向き (度) から前の向き (+Z が前・Y が上・+X が右。yaw は右へ、pitch は上へ)。
Vec3 PhotoForward(float yaw, float pitch);
// 前の向きから (yaw, pitch) (度)。
Vec2 PhotoAngles(Vec3 forward);
// 位置を `origin` から `limit` 以内に (0 以下: そのまま)。
Vec3 KeepNear(Vec3 p, Vec3 origin, float limit);
// 1 フレーム動かした位置 (3D: 前・右は向きから、上は世界の Y。2D (flat): 右は x、前と上は y)。
Vec3 MovePhotoCamera(Vec3 position, const PhotoControls& c, float yaw, float pitch, bool flat, float speed, float dt);

// --- 遊んでいる間 -----------------------------------------------------------------------------------
class PhotoState {
public:
    // ゲームの設定 (「使う」と離れてよい距離)。null: 「使う」を見ない・距離は制限なし (テスト)。
    const GameSettings* settings = nullptr;
    bool Active() const { return active_; }
    int Camera() const { return camera_; }
    // ゲームのカメラ `camera` (SystemContext::camera) で入る。カメラが無い・居場所が分からない・もう入っている・ゲームの設定で
    // 「使う」がオフ: false。
    bool Enter(Scene& scene, ScriptWorld& world, uint64_t camera);
    void Exit(Scene& scene, ScriptWorld& world);
    // 1 フレーム (スクリプトとシステムの後): 開くキーで入る / 出る、入っている間はカメラを動かして置き直す。dt: 実際の秒。
    void Frame(Scene& scene, ScriptWorld& world, const PhotoModeSettings& settings, float dt, uint64_t camera);
    // シーンを切り替えた: 前のシーンのカメラは無いので、入っていれば戻さずに出る。
    void SceneSwitched() { switched_ = true; }
    PhotoLook& Look() { return look_; }
    const PhotoLook& Look() const { return look_; }
    Vec3 Position() const { return position_; }
    Vec2 Angles() const { return {yaw_, pitch_}; }

private:
    void Place(Scene& scene, ScriptWorld& world);
    void Left(ScriptWorld& world);

    bool active_ = false;
    bool flat_ = false;      // 2D (上下左右に動かす・向きは変えない)
    bool switched_ = false;  // シーンを切り替えた (次の Frame で、戻さずに出る)
    bool keptUiHidden_ = false;
    int camera_ = 0;
    const PhotoSpaceInfo* space_ = nullptr;
    std::any kept_;
    GhostPose keptPose_;
    float keptTimeScale_ = 1;
    Vec3 origin_{0, 0, 0}, position_{0, 0, 0};
    float yaw_ = 0, pitch_ = 0;
    float limit_ = 0;  // 離れてよい距離 (入った時の設定)
    PhotoLook look_;
};

inline constexpr char kPhotoServiceName[] = "rm_engine.game_production.photo";
std::unique_ptr<PlayService> CreatePhotoService(const PlayHost& host);
// Play のサービスの中のフォトモード (無い: null)。
PhotoState* PhotoStateOf(const ScriptWorld& world);

// スクリプトの表 (RM_PART_PHOTO。ctx は ScriptWorld)。
const ScriptApiPart& ScriptPhotoPart();

// 写真の置き場: エディターの Play は <プロジェクト>/Library/Screenshots、書き出したゲームは ピクチャ\<exe の名前>。
std::filesystem::path ProjectPhotoFolder(const std::filesystem::path& project);
std::filesystem::path GamePhotoFolder(std::wstring_view exeName);

}  // namespace rm::game_production
