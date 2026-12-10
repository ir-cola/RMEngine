#pragma once
// プラグインがアセットのパネルの右クリックに足す操作 (1 つのファイルを選んだとき。拡張子で合う物だけ出る):
// 地形の「高さの絵から地形を作る」(16 ビットの PNG・RAW → 新しい .rmterrain。docs/TERRAIN.md 段階 9) など。核は操作の
// 中身を知らない: 選んだファイルと、新しいファイルを作る道を渡すだけ。
//
//   // プラグインの RegisterEditor で:
//   static const editor::AssetAction kToTerrain{".png,.raw,.r16", TrKey(L"高さの絵から地形を作る"), &MakeTerrainFrom};
//   registry.Contribute(editor::kAssetActionPoint, kToTerrain);
//
// 作ったファイルは Undo しても残る (「作成」と同じ)。

#include <filesystem>
#include <functional>
#include <string>

namespace rm::editor {

inline constexpr char kAssetActionPoint[] = "core.asset_action";

struct AssetActionContext {
    std::filesystem::path file;  // 選んだファイル
    std::string guid;            // そのアセットの ID
    // 選んだファイルと同じフォルダに、新しいファイル "<baseName><extension>" (使われていれば 2、3 …) を中身 `bytes` で作る。
    // 空: 作れた (`made` があれば、作ったファイルの場所: その隣に別のファイルを置くとき)。そうでなければその理由
    // (画面の言語で。パネルにも出る)。
    std::function<std::wstring(const std::string& baseNameUtf8, const std::string& extension, const std::string& bytes, std::filesystem::path* made)> newFile;
    // Assets/ の中のファイル `file` (操作が今書いたものでもよい) のアセット ID。調べを待たずに今その .meta を書く。
    // Assets/ の外・無い: 空 (タイルマップの「タイルマップに変換」: 書いたタイルセットと、マップが指す画像の ID)。
    std::function<std::string(const std::filesystem::path& file)> idOf;
};

struct AssetAction {
    const char* extensions = "";       // 小文字の拡張子をカンマで (".png,.raw")
    const wchar_t* label = nullptr;    // TrKey: メニューの項目
    // 選んだときに (このフレームの後で) 呼ぶ。うまくいかなかったわけはコンソールへ (log::Warn)。
    void (*run)(const AssetActionContext& context) = nullptr;
};

}  // namespace rm::editor
