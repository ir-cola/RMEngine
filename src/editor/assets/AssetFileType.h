#pragma once
// プラグインが作るアセットのファイルの種類 (中身はプラグインの RM_STRUCT 1 つをそのまま JSON にしたもの -
// ゲーム制作 × 3D のマテリアル .rmmat): アセットのパネルの右クリック「作成 ▸ <label>」で新しいファイルを
// 作り、そのファイルを選ぶとインスペクターで中身を編集できる。核はその中身の意味を知らない: 型の表
// (reflect) を辿って読み・書き・インスペクターを作るだけ (憲法 1)。
//
//   // プラグインの RegisterEditor で:
//   static const editor::AssetFileType kMaterial{".rmmat", kMaterialKind, &reflect::TypeOf<Material>, TrKey(L"マテリアル"),
//                                                TrKey(L"新しいマテリアル"), "Materials", TrKey(L"…")};
//   registry.Contribute(editor::kAssetFileTypePoint, kMaterial);
//
// 編集は 1 つずつソフトの履歴に積む (Ctrl+Z で前の中身に戻る。憲法 7)。中身はすぐにエディターの
// 持つもの (AssetLibrary::QueueContent / SoftwareHost::AssetContent: シーンビューがすぐ読む) になり、
// 編集が終わったとき (ボタンを離した・入力が済んだ) にファイルへ書く。知らないキーは書き戻す (憲法 6)。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"
#include "editor/plugin/Software.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::editor {

class PluginRegistry;

inline constexpr char kAssetFileTypePoint[] = "core.asset_file_type";

// 自前の画面でアセットの中身を編集するときの窓 (AssetFileType::open)。コピーしてよい。
struct AssetContentAccess {
    std::string guid;
    // 今の中身 (書いていない編集を含む)。消えた: nullopt。
    std::function<std::optional<std::string>()> content;
    // 中身を `after` に (前と同じなら何もしない)。Undo の 1 件 (`merge` != 0: 同じ鍵が続く間は 1 件)。
    std::function<void(std::string after, std::string label, uint64_t merge)> set;
    // ほかのアセットのファイル (今の場所。空: 無い)。中身が名指す画像を読むのに。
    std::function<std::filesystem::path(const AssetRef& ref)> assetFile;
    // プロジェクトの Assets/ のフォルダ (新しいファイルを作る所)。
    std::function<std::filesystem::path()> assetsDir;
    // Assets/ の中に書いたばかりのファイルのアセット (調べを待たずに id をもらう。Assets/ の外: 空)。
    std::function<AssetRef(const std::filesystem::path& file)> assetOf;
};

// 「作成」で作るものの 1 つ (AssetFileType::choices)。
struct AssetCreateChoice {
    std::wstring label;    // メニューの項目 (画面の言語で)
    std::wstring newName;  // 新しいファイルの名前 (拡張子なし)
    std::string bytes;     // 中身
};

struct AssetFileType {
    const char* extension = nullptr;  // ".rmmat" (小文字)
    const char* kind = nullptr;       // ファイルの "kind" の値。違うファイルは編集しない (null: 見ない)
    const reflect::TypeDesc& (*type)() = nullptr;  // ファイル = この型の reflect::Save (新しいファイルは既定値)
    const wchar_t* label = nullptr;    // TrKey: 「作成」のメニューの項目と、インスペクターの見出し
    const wchar_t* newName = nullptr;  // TrKey: 新しいファイルの名前 (拡張子なし。使われていれば 2、3 …)
    // 何も選んでいないときに作る所 (Assets/ の下のフォルダ。無ければ作る)。null: Assets/ の一番上。
    // フォルダかファイルを選んでいれば、そのフォルダ (ファイルならそれがあるフォルダ) に作る。
    const char* folder = nullptr;
    const wchar_t* note = nullptr;  // TrKey: インスペクターの見出しの下の 1 行 (null: 決まった説明)
    // 省略可: 欄を自動で並べる代わりに、自前のブロックで編集する (コマのクリップ集の格子と帯)。アセットを選んだとき
    // 1 回呼び、返した関数のブロックを見出しの下に並べる。null: `type` の欄を自動で。
    std::function<std::vector<InspectBlock>()> (*open)(const AssetContentAccess& access) = nullptr;
    // 省略可: 自動で並べた欄の後ろに足すブロック (マテリアル: 「シェーダー」の欄のシェーダーが宣言する欄)。
    // アセットを選んだとき 1 回呼ぶ。`open` があるときは使わない。
    std::function<std::vector<InspectBlock>()> (*more)(const AssetContentAccess& access) = nullptr;
    // 省略可: 「作成」で作る新しいファイルの中身 (地形: 見本の起伏を付けた区画)。null: `type` の既定値を保存したもの。
    std::string (*fresh)() = nullptr;
    // 省略可: 「作成 ▸ (label)」の下に今出す項目 (データのアセット: スクリプトの型ごと)。あるときは `type` / `fresh` の 1 項目の代わり。
    // 空なら何も出さない。
    std::vector<AssetCreateChoice> (*choices)() = nullptr;
};

// そのファイル名 (拡張子で) の種類。なければ null。
const AssetFileType* FileTypeFor(const PluginRegistry& registry, std::string_view fileName);

}  // namespace rm::editor
