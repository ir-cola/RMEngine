#pragma once
// データのアセット (2026-12-18。設計 docs/NEXT_DESIGN.md 19-4): スクリプトで書いた RM_STRUCT の型の値を、アセット (.rmdata) に置いたもの。
//
//   ファイル: {"kind": "rm_engine.data", "format": 1, "type": "Item", "data": {…その型の reflect::Save…}}
//     (値は "data" の下: 型の欄の名前が "kind" や "type" でもぶつからない)。知らないキーは読んだまま書き戻す (憲法 6)
//   型: スクリプトの DLL が出す RmDataTypes (ScriptModule::DataTypes)。エディターはアセットのパネルの「作成 ▸ データ ▸ (型)」で作り、
//     インスペクターで値を書く (game_production/editor/DataAssetEditor)
//   読む: スクリプトの rm::DataRef<T>::Get / rm::Data::All / Find (部分 RM_PART_DATA)。DataCache が初めて読むときに作り、Play の間持つ。
//     値は DLL の型の物なので、DLL を外す前 (ScriptWorld::AllScriptsEnded) に消す
//   ★ 拡張子 .rmdata はタイルマップの区画のファイル (SceneData/・SceneData.h) と同じ。あちらは Assets/ の外で "kind" も違う

#include "base/Json.h"
#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Object.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

inline constexpr char kDataAssetKind[] = "rm_engine.data";
inline constexpr char kDataAssetExtension[] = ".rmdata";
inline constexpr int kDataAssetFormat = 1;

// プロジェクトの .rmdata 1 つ (ホストが一覧を作る)。name: ファイルの名前 (.rmdata を除く)。
struct DataAssetEntry {
    std::string guid;
    std::string name;
};

// ファイルの中身。
struct DataDoc {
    std::string type;  // 型の C++ の名前
    json::Value data;  // その値 (reflect::Save の形)
};
// 読む。JSON でない・kind が違う・型が無い: nullopt と *why。
std::optional<DataDoc> ParseDataAsset(std::string_view bytes, std::string* why = nullptr);
// 新しいファイルの中身 (`doc` は今のファイル: 知らないキーを残す。無ければ作る)。
std::string WriteDataAsset(std::string_view type, const json::Value& data, const json::Value* doc = nullptr);
// その型の既定値のファイル (「作成 ▸ データ」)。
std::string FreshDataAsset(const DataTypeInfo& type);
// ファイルの名前 ("Assets/Data/Sword.rmdata") から名前 ("Sword")。.rmdata でなければ空。
std::string DataAssetName(std::string_view file);

// 遊んでいる間に読んだ値。読むだけ (スクリプトには const で渡す)。
class DataCache {
public:
    using Reader = std::function<std::optional<std::string>(const AssetRef&)>;
    using TypeOf = std::function<const reflect::TypeDesc*(std::string_view name)>;
    using Log = std::function<void(int level, std::string_view text)>;
    DataCache(std::vector<DataAssetEntry> entries, Reader read, TypeOf typeOf, Log log = {});

    // guid の値 (型 `type` のもの)。無い・型が違う・読めない: null (1 回だけ知らせる)。
    const void* Get(std::string_view guid, std::string_view type);
    // その型の全部 (名前の順。同じ名前は guid の順)。
    const std::vector<const void*>& All(std::string_view type);
    // 名前で (同じ名前が 2 つ以上: 最初の物)。
    const void* Find(std::string_view type, std::string_view name);
    // 値の名前 (知らない値: null)。
    const std::string* NameOf(const void* value) const;

private:
    struct Loaded {
        std::string name, type;
        reflect::Object object;
        reflect::Unknowns unknowns;
        bool ok = false;
    };
    Loaded* Load(const DataAssetEntry& e);
    void Tell(int level, const std::string& text);

    std::vector<DataAssetEntry> entries_;
    Reader read_;
    TypeOf typeOf_;
    Log log_;
    std::map<std::string, std::unique_ptr<Loaded>, std::less<>> byGuid_;
    std::map<std::string, std::vector<const void*>, std::less<>> byType_;  // All の答え (初めて聞かれたとき作る)
    std::map<const void*, const Loaded*> byValue_;
    std::vector<std::string> told_;
};

// ScriptWorld の DataCache (無ければ world.dataAssets / asset / dataType から作る。どれかが無い: null)。
DataCache* DataCacheOf(ScriptWorld& world);

// スクリプトの表 (RM_PART_DATA。ctx は ScriptWorld)。
const ScriptApiPart& ScriptDataPart();

}  // namespace rm::game_production
