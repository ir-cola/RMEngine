#pragma once
// システム: 毎フレームゲームを動かすもの (ECS の S)。ゲーム制作は、どのシステムが何をするかを
// 知らない。プラグインが部品 (Components.h) と同じようにシステムを渡す:
//
//   // プラグインのランタイムの部分 (runtime/Register.cpp - core/RuntimeRegistry.h) に書く。
//   // 書き出したゲームも、エディターの Play と同じ一覧を読める:
//   static const game_production::SystemInfo kSpin{"回り続ける", game_production::SystemPhase::Frame, 0, &RunSpin};
//   registry.Contribute(game_production::kSystemPoint, kSpin);
//
// 種類は 2 つ:
//   Fixed  ゲーム設定の 物理の刻み (fixedTimestep) の刻みで動く: 1 フレームに 0 回、1 回、またはそれ以上。
//          PC がどれだけ速くても同じに動く (物理、ゲームのルール)。
//   Frame  前回からの時間を受け取って、1 フレームに 1 回動く (見た目: 回る、アニメーション)。
// 毎フレーム: まず Fixed の刻みすべて、そのあと Frame のシステム。同じ種類の中では `order` (小さい
// ほうが先)、そのあとは渡された順。
//
// 純粋 (ランタイム: エディターも描画もファイルも使わない)。tests/TestSystems.cpp でテストする。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <span>
#include <string_view>
#include <vector>

namespace rm::game_production {

class GlobalStore;
struct GameSettings;

// PluginRegistry の口: 項目は SystemInfo (static)。
inline constexpr char kSystemPoint[] = "rm_engine.game_production.system";

enum class SystemPhase { Fixed, Frame };

// アセットの中身。それを必要とするシステム (メッシュコライダーのモデル) 向けに、ホストがそこへ行く道を渡す。
struct AssetAccess {
    // ゲームが持っているままのバイト列 (書き出したゲーム: .rmpak から。ベイク済み)。nullopt: なし。
    std::function<std::optional<std::string>(const AssetRef&)> bytes;
    // ディスク上のファイル (エディター: プロジェクトの Assets/...)。空: なし。
    std::function<std::filesystem::path(const AssetRef&)> file;
    // 書き出したゲームの中のパスのバイト列 (アセットの焼いた物が名指す別のファイル: "Baked/<id>/clip0.rmclip")。nullopt: なし。
    std::function<std::optional<std::string>(std::string_view path)> path;
    // そのアセットのファイルの名前 (拡張子なし。"Opening"。タイムラインの TimelineDone の e.text)。空: 分からない。
    std::function<std::string(const AssetRef&)> name;
};

// システムが頼むスクリプトのフック (物理の接触 ...): フレームの固定の刻みの後に、`entity` の始まった
// スクリプトすべてに、スクリプトの順で呼ぶ (ScriptRunner::Deliver)。`other` が付く。フックの番号は
// RmAbi.h の RM_HOOK_*  (ゲーム制作は、システムが何かを知らない)。
struct HookCall {
    int entity = 0;
    int hook = 0;
    int other = 0;
};

// システムがスクリプトに送るイベント (クリップのイベント ...)。送り手はエンジン (rm::Event::sender は無効)。
// 届け方は rm::Events::SendTo と同じ: このフレームの Tick の後に、`target` のスクリプトの OnEvent へ
// (ホストが ScriptWorld::events に移す: QueueSystemEvents)。
struct SystemEvent {
    int target = 0;
    std::string name;
    double number = 0;
    std::string text;
    int entity = 0;  // 運ぶエンティティ (rm::Event::entity。0: なし)
};

// システムが動くたびに受け取るもの。
struct SystemContext {
    Scene& scene;
    float dt = 0;          // 秒数: 固定の刻み (Fixed) か、前のフレームからの時間 (Frame)
    double time = 0;       // この実行より前のゲーム内の秒数
    uint64_t frame = 0;    // これより前に動いたフレーム数 (最初のフレームは 0)
    // 今ゲームが見ているエンティティ (その id。0: なし)。Play の開始時は、ゲーム設定の 最初のカメラ に
    // なる。システムはこれを別のエンティティにして、ゲームのカメラを切り替える (何がエンティティを
    // カメラにするかは空間の仕事: 3D の Camera 部品 ...)。
    uint64_t camera = 0;
    // スクリプトへのフックの届け先 (null: 届ける者がいない。頼むことがない)。
    std::vector<HookCall>* hooks = nullptr;
    // ホストのアセット (null: なし)。
    const AssetAccess* assets = nullptr;
    // スクリプトへのイベントの届け先 (null: 届ける者がいない)。
    std::vector<SystemEvent>* events = nullptr;
    // ほかのプラグインの口を読む (つなぎが差し出したもの。null: 無い = テスト)。
    const RuntimeRegistry* registry = nullptr;
    // ゲームのグローバル変数 (読むだけ。道の分岐の切り替え ...。null: 無い = テスト)。
    const GlobalStore* globals = nullptr;
    // セーブのフォルダ (ScriptWorld::saveFolder。ゴーストのファイル。null: 無い = テスト)。
    const std::filesystem::path* saveFolder = nullptr;
    // ゲームの設定 (読むだけ。物理の当たる組み合わせ …。Play 中に変えた値も見える。null: 無い = テスト)。
    const GameSettings* settings = nullptr;
};

struct SystemInfo {
    const char* name = "";  // コンソール用 (ログと同じく日本語)
    SystemPhase phase = SystemPhase::Frame;
    int order = 0;
    void (*run)(SystemContext& ctx) = nullptr;
};

// `type` の部品すべて。動くエンティティのもの (そのエンティティも親もすべて 有効)。階層の順で。
// その型を複数持つエンティティは、それぞれを順に返す。プラグインが無い部品は返さない。
// 見るのは、始めたときにその型を持っていたエンティティ (fn が途中でほかのエンティティに足した物は次の回から)。
void ForEachComponent(Scene& scene, std::string_view type, const std::function<void(SceneEntity&, Component&)>& fn);
// 物ごとの時間の速さ (ヒットストップ: LocalTime.h) は LocalTimeReader で引く: dt * reader(e.data.id)。

// プラグインが渡したシステム (そのランタイムの部分)。渡された順。ゲームが動かすのはこれ
// (SystemRunner::SetSystems が並べ替える)。
std::vector<const SystemInfo*> RegisteredSystems(const RuntimeRegistry& registry);

// ゲームが見通す部品の型 (ComponentInfo::camera)。それぞれ 1 回だけ。
std::vector<std::string> CameraTypes(const RuntimeRegistry& registry);
// シーン設定の型 (SceneSettingInfo)。それぞれ 1 回だけ、渡された順 (Scene::SetSettingTypes)。
std::vector<const reflect::TypeDesc*> SettingTypes(const RuntimeRegistry& registry);
// Play を始めるシーンのカメラ (Play、ゲーム、切り替えた先のシーン): `wanted` (ゲーム設定の
// 最初のカメラ) が、このシーンのエンティティでカメラ部品を持つならそれ。そうでなければ、カメラ部品を
// 持つ最初の動いているエンティティ (階層の順)。無ければ 0。
uint64_t SceneCamera(const Scene& scene, const std::vector<std::string>& cameraTypes, uint64_t wanted);

// シーン (Play するコピー) の上でシステムを動かす。ゲームの時計と、固定の刻みの余りを持つ。
class SystemRunner {
public:
    // 1 フレームでの Fixed の刻みの上限。とても長くかかったフレーム (ブレークポイント、ウィンドウを
    // ドラッグ) で、追いつくために何百ステップも動かさないようにする。
    static constexpr int kMaxFixedSteps = 8;

    void SetSystems(std::span<const SystemInfo* const> systems);
    const std::vector<const SystemInfo*>& Systems() const { return systems_; }

    // 最初に戻す (Play をもう一度押した)。
    void Reset();
    // `dt` 秒の 1 フレーム (負: 0)。`fixedStep` <= 0: Fixed の刻みなし。動いた Fixed の刻みの数を返す。
    // `beforeFixed`: Fixed の刻みごとに、その刻みのシステム (物理) より前に呼ぶ (引数は刻みの秒数。スクリプトの OnFixedUpdate)。
    int Advance(Scene& scene, double dt, float fixedStep, const std::function<void(float)>& beforeFixed = {});

    double Time() const { return time_; }
    uint64_t Frames() const { return frames_; }
    // ゲームが見通すカメラ (SystemContext::camera): Play の開始時に設定し、システムが変える。Reset で 0 になる。
    void SetCamera(uint64_t entity) { camera_ = entity; }
    uint64_t Camera() const { return camera_; }
    // システムがアセットを読む方法 (SystemContext::assets)。
    void SetAssets(AssetAccess a) { assets_ = std::move(a); }
    // システムが口を読む registry (SystemContext::registry。ホストより長く生きるもの)。
    void SetRegistry(const RuntimeRegistry* registry) { registry_ = registry; }
    // システムが読むグローバル変数 (SystemContext::globals。ホストの ScriptWorld::globals: ホストより長く生きるもの)。
    void SetGlobals(const GlobalStore* globals) { globals_ = globals; }
    void SetSaveFolder(const std::filesystem::path* folder) { saveFolder_ = folder; }
    // システムが読むゲームの設定 (SystemContext::settings。ホストのもの: ホストより長く生きるもの)。
    void SetSettings(const GameSettings* settings) { settings_ = settings; }
    // 最後の Advance でシステムが頼んだフック (ScriptRunner::Deliver 用)。
    const std::vector<HookCall>& Hooks() const { return hooks_; }
    // 最後の Advance でシステムが送ったイベント (ホストが QueueSystemEvents で ScriptWorld に移す)。
    const std::vector<SystemEvent>& Events() const { return events_; }

    // 最後の Advance で動いた固定の刻みの数 (時間は base/Profiler に)。
    int LastSteps() const { return lastSteps_; }

private:
    std::vector<const SystemInfo*> systems_;  // Fixed が先、そのあと Frame。それぞれの中は order 順
    double time_ = 0;
    double fixedTime_ = 0;  // Fixed の刻みが進んだところまでのゲーム内の時間
    double carry_ = 0;      // まだ Fixed の刻みで消化していない時間
    uint64_t frames_ = 0;
    uint64_t camera_ = 0;
    std::vector<HookCall> hooks_;
    std::vector<SystemEvent> events_;
    AssetAccess assets_;
    const RuntimeRegistry* registry_ = nullptr;
    const GlobalStore* globals_ = nullptr;
    const std::filesystem::path* saveFolder_ = nullptr;
    const GameSettings* settings_ = nullptr;
    int lastSteps_ = 0;
    // システムを 1 つ動かす (プロファイラが記録していれば時間を測る)。
    void Run(size_t index, SystemContext& ctx);
};

}  // namespace rm::game_production
