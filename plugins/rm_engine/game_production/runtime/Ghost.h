#pragma once
// ゴースト (2026-12-11。設計 docs/NEXT_DESIGN.md 13-4、決まり docs/REPLAY.md 6 章): 物の世界での位置・回転・大きさを 1 秒に
// 30 回記録し、別の物をその道で動かす (タイムアタックの前の走り)。入力のリプレイ (Replay.h: 世界ごと最初から動かし直す) とは
// 別の仕組み: 今遊んでいる世界に、前の走りを並べる。書き出したゲームでも動く。
//
//   部品「ゴースト」(Ghost): 記録する / 再生する・名前・自動で始める・くり返す・記録が無いときは隠す
//   スクリプト: rm::Ghost::Record / Save / Play / Stop … (部分 RM_PART_GHOST。RM.h)
//   ファイル: セーブと同じフォルダ (エディターの Play: <プロジェクト>/Library/Saves、ゲーム: %LOCALAPPDATA%\<exe>\Saves) の
//     ghost_<名前>.json = { "kind": "rm_engine.ghost", "format": 1, "rate": 30, "length": 秒,
//                           "samples": [[位置 x, y, z, 回転 x, y, z (度), 大きさ x, y, z], …] }
//   位置・回転・大きさは世界での値 (PlaceInfo::ghostRead / ghostWrite: 3D / 2D のつなぎ)。再生する物が別の親の下でも、
//   世界で同じ所を通る。間は、位置と大きさは直線、回転は角度ごとに近い向きで (1 / 30 秒の間なので十分なめらか)。
//   時間はゲームの時間 (時間の倍率が効く)。
// 動かすのはシステム「ゴースト」(毎フレーム。スクリプトの Tick と物理の固定の刻みの後: 記録は動いた後の位置、再生は物理で
// 動かさない物に付ける)。記録と再生はシーンの PlayState (■ でシーンのコピーと一緒に消える)。

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::game_production {

class Scene;
struct SystemContext;

RM_ENUM(Label="ゴーストですること")
enum class GhostMode {
    RM_ITEM(Label="記録する") Record,
    RM_ITEM(Label="再生する") Play,
};

RM_STRUCT(Label="ゴースト")
struct Ghost {
    RM_PROPERTY(Edit, Label="すること", Tooltip="記録する: この物の位置・回転・大きさを記録します (残すのはスクリプトの rm::Ghost::Save)。再生する: その名前の記録でこの物を動かします")
    GhostMode mode = GhostMode::Record;
    RM_PROPERTY(Edit, Label="名前", Tooltip="記録の名前 (英字・数字・_・- だけ)。セーブと同じフォルダの ghost_<名前>.json です")
    std::string name = "ghost";
    RM_PROPERTY(Edit, Label="自動で始める", Tooltip="ゲームが始まった (またはこの物が出てきた) ときから記録 / 再生します。オフ: スクリプトの rm::Ghost::Record / Play で始めます")
    bool autoStart = true;
    RM_PROPERTY(Edit, Label="くり返す", Tooltip="再生: 終わったら最初からもう一度。オフ: 最後の所で止まります")
    bool loop = false;
    RM_PROPERTY(Edit, Label="記録が無いときは隠す", Tooltip="再生: その名前の記録がまだ無いとき (初めて遊ぶとき)、この物を無効にします")
    bool hideWithout = true;
};

inline constexpr char kGhostKind[] = "rm_engine.ghost";
inline constexpr int64_t kGhostFormat = 1;
inline constexpr float kGhostRate = 30;  // 1 秒に記録する回数

// 記録 1 本。samples[i] の時刻は i / rate、ただし最後のものは length (記録を書いたときの時刻)。
struct GhostTrack {
    float rate = kGhostRate;
    float length = 0;
    std::vector<GhostPose> samples;
};

// 時刻 `t` (0..length にまとめる) の形。間は補う。samples が空: 既定の形。
GhostPose SampleGhost(const GhostTrack& track, float t);
// 2 つの形の間 (k = 0..1)。回転は角度ごとに近い向きで。
GhostPose MixGhostPose(const GhostPose& a, const GhostPose& b, float k);
json::Value GhostToJson(const GhostTrack& track);
std::optional<GhostTrack> GhostFromJson(const json::Value& doc, std::string* why);
// 名前に使えるか (英字・数字・_・-、1〜64 文字: ファイルの名前になる)。
bool GhostNameOk(std::string_view name);
std::filesystem::path GhostFile(const std::filesystem::path& folder, std::string_view name);

// 遊んでいる間の、1 つの物の記録 / 再生。
struct GhostRun {
    bool recording = true;
    GhostTrack track;
    float time = 0;        // 始めてからのゲームの秒数
    GhostPose last;        // 記録: 前のフレームの形 (その間の 1 / 30 秒の所を補う)
    bool loop = false;     // 再生: くり返す
};
// シーンの PlayState (キー kGhostState): 物の id ごとの記録 / 再生と、「自動で始める」をもうした物。
inline constexpr char kGhostState[] = "rm_engine.game_production.ghosts";
struct GhostWorld {
    std::unordered_map<int, GhostRun> runs;
    std::unordered_set<int> autoDone;
};

// 記録を始める / 再生を始める / やめる (スクリプトの API とシステムの「自動で始める」が使う)。log: うまくいかない理由。
bool StartGhostRecording(Scene& scene, const RuntimeRegistry& registry, int entity, const std::function<void(std::string_view)>& log);
bool StartGhostPlaying(Scene& scene, const RuntimeRegistry& registry, int entity, GhostTrack track, bool loop);
// 今までの記録 (その時刻の最後の形を足したもの)。記録していない: nullopt。
std::optional<GhostTrack> GhostRecorded(Scene& scene, const RuntimeRegistry& registry, int entity);
// ファイルから読む / ファイルに書く。
std::optional<GhostTrack> ReadGhostFile(const std::filesystem::path& folder, std::string_view name, std::string* why);
bool WriteGhostFile(const std::filesystem::path& folder, std::string_view name, const GhostTrack& track, std::string* why);

// システム「ゴースト」の 1 回 (毎フレーム)。saveFolder: ファイルの置き場 (空: 自動で始める再生はできない)。
void StepGhosts(Scene& scene, const RuntimeRegistry& registry, const std::filesystem::path& saveFolder, float dt,
                const std::function<void(int level, std::string_view text)>& log);
void RunGhostSystem(SystemContext& ctx);

// スクリプトの表 (RM_PART_GHOST。ctx は ScriptWorld)。
const RmGhostApi& GhostApi();

}  // namespace rm::game_production
