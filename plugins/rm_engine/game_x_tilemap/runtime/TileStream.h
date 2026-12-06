#pragma once
// ゲーム制作 × タイルマップ - とても大きなマップ (docs/TILEMAP.md 3-5・段階 6)。グリッドの「区画を外のファイルに出す」を
// 入れたマップは、保存すると区画が SceneData/<シーンの id>/<層の id>/<x>_<y>.rmdata に出て、層は区画の一覧
// (`external`: 場所と中身の指紋) だけを持つ。
//
//   エディター          開くときに全部戻す (JoinSceneData)。塗るのも Play もふつうのマップと同じ
//   書き出したゲーム    戻さない。システム「タイルの区画の読み込み」が、カメラと動く物のまわりの区画だけを
//                       読み、遠ざかった区画は (変えていなければ) 手放す。描画・当たり・ナビ・セーブは
//                       読んである区画だけを見る
//
// 変えた区画は手放さない。空になった区画は「全部空」の区画として残す (読み直して元に戻らないように)。
// tests/TestTilemap.cpp。

#include "rm_engine/game_production/runtime/SceneData.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rm::game_x_tilemap {

// 区画の文字の指紋 (FNV-1a 64、16 進)。
std::string ChunkHash(const std::string& cells);
// "<folder>/<x>_<y>.rmdata"
std::string ChunkFile(const std::string& folder, int x, int y);
// 区画の文字を層に書く (空: 消す。外のファイルにある区画は「全部空」を残す)。
void SetLayerChunk(TileLayer& layer, int x, int y, std::string cells);
// 外のファイルの区画 (x, y) がまだ読まれていなければ `read` で読んで足す。外に無い区画は何もしない。
// 読めなかった: false。
using ChunkRead = std::function<std::optional<std::string>(const std::string& path)>;
bool EnsureChunk(TileLayer& layer, int x, int y, const ChunkRead& read);

// シーンの重い部分の口 (保存で区画を外のファイルに / エディターで戻す / 書き出しの一覧)。
const game_production::SceneDataInfo& TileSceneData();

// システム (固定の刻み、物理より前): 書き出したゲームで、まわりの区画を読み・遠い区画を手放す。
void RunTileStream(game_production::SystemContext& ctx);

// カメラのまわり・動く物のまわりで読む区画の半径 (区画の数)。2D のカメラは見える範囲が入るまで広げる
// (多くて kMaxCameraChunks)。
inline constexpr int kCameraChunks = 3, kMoverChunks = 1, kMaxCameraChunks = 32;

}  // namespace rm::game_x_tilemap
