#pragma once
// ゲーム制作 - シーンの重い部分をシーンのファイルの外に (とても大きなタイルマップの区画: docs/TILEMAP.md 3-5)。
// 外のファイルは <プロジェクト>/SceneData/<シーンの id>/… (Assets の外: .meta を作らない)。
//
//   保存      シーンの JSON (Scene::Save) を SplitSceneData が軽くし、外のファイルを返す (中身の無い物は
//             「今のファイルを残す」)。同じフォルダの、返さなかったファイルは消してよい
//   読む      エディターは JoinSceneData で戻してから Scene::Load。書き出したゲームは戻さない (部品が
//             必要な分だけ読む: タイルの区画はカメラのまわりから)
//   書き出し  SceneDataPaths の指すファイルを、同じパスで .rmpak に入れる
//
// 口 rm_engine.game_production.scene_data に部品の持ち主が答える。純粋 (読むのは渡された関数で)。
// tests/TestTilemap.cpp。

#include "base/Json.h"
#include "core/RuntimeRegistry.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

inline constexpr char kSceneDataPoint[] = "rm_engine.game_production.scene_data";
inline constexpr char kSceneDataFolder[] = "SceneData";
inline constexpr char kSceneDataExtension[] = ".rmdata";

struct SceneDataFile {
    std::string path;                  // プロジェクトのフォルダから ("SceneData/<id>/…")
    std::optional<std::string> bytes;  // nullopt: 今のファイルを残す (読めなかった分)
};
using SceneDataRead = std::function<std::optional<std::string>(const std::string& path)>;

struct SceneDataInfo {
    // `doc` から外に出す分を抜き、`out` に足す。`folder` = "SceneData/<シーンの id>"。
    void (*split)(json::Value& doc, const std::string& folder, std::vector<SceneDataFile>& out) = nullptr;
    // 抜いた分を `read` で読んで `doc` に戻す。読めない分は抜いたまま (次の split で残る)。
    void (*join)(json::Value& doc, const SceneDataRead& read, std::vector<std::string>& warnings) = nullptr;
    // `doc` が指している外のファイル。
    void (*list)(const json::Value& doc, std::vector<std::string>& out) = nullptr;
};

void SplitSceneData(json::Value& doc, const RuntimeRegistry& registry, std::string_view sceneId, std::vector<SceneDataFile>& out);
void JoinSceneData(json::Value& doc, const RuntimeRegistry& registry, const SceneDataRead& read, std::vector<std::string>& warnings);
std::vector<std::string> SceneDataPaths(const json::Value& doc, const RuntimeRegistry& registry);
// "SceneData/<id>"。
std::string SceneDataFolderOf(std::string_view sceneId);

}  // namespace rm::game_production
