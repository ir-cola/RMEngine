#pragma once
// ゲーム制作 - 遊ぶ人の設定 (docs/ACCESSIBILITY.md 2-a・docs/LOD.md 2-d)。セーブの所の options.json:
//   { "kind": "rm_engine.player_options", "format": 1, "<組の名前>": { 変えた値 }, ... }
// ファイルの仕組み (読み書き) はゲーム制作が持ち、中身の組はプラグインが口 kPlayerOptionPoint に差し出す
// (PlayerOptionGroup: 名前と RM_STRUCT の型。3D は「画質」・アクセシビリティは自分の組)。値の定義は組ごとに 1 つの型 (憲法 1)。
// 知らない組と知らないキーは捨てずに書き戻す (憲法 6: 入っていないプラグインの組も残る)。

#include "base/Json.h"
#include "core/reflect/Data.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rm::game_production {

inline constexpr char kPlayerOptionsKind[] = "rm_engine.player_options";
inline constexpr int kPlayerOptionsFormat = 1;
inline constexpr wchar_t kPlayerOptionsFileName[] = L"options.json";  // セーブの所 (input.json・language.json の隣)

// 口: プラグインが差し出す遊ぶ人の設定の組 (`name` は options.json のキー。英字・数字・_)。
inline constexpr char kPlayerOptionPoint[] = "rm_engine.game_production.player_option";
struct PlayerOptionGroup {
    const char* name = "";
    const reflect::TypeDesc& (*type)() = nullptr;  // RM_STRUCT の型 (&reflect::TypeOf<T>)
};

class PlayerOptions {
public:
    // options.json の中身から (違う種類・壊れている: 空)。
    static PlayerOptions FromJson(const json::Value& doc);
    json::Value ToJson() const;

    // 組 `group` があるか (遊ぶ人がまだ変えていない: false)。
    bool Has(std::string_view group) const { return doc_.Find(group) != nullptr; }
    // 組の値 (無い欄は既定のまま。範囲の外の値は型の Min / Max にそろう)。
    template <class T>
    T Get(std::string_view group) const {
        T v{};
        if (const json::Value* g = doc_.Find(group); g && g->IsObject()) reflect::Load(v, *g);
        return v;
    }
    // 組の値を書く (その組の知らないキーは残す)。
    template <class T>
    void Set(std::string_view group, const T& v) {
        SetGroup(group, reflect::Save(v));
    }
    // 組を消す (作る人の既定に戻す)。
    void Reset(std::string_view group) { doc_.Erase(group); }

private:
    void SetGroup(std::string_view group, json::Value saved);
    json::Value doc_ = json::Value::MakeObject();  // (kind / format は ToJson が付ける)
};

// セーブの所の options.json を読む (無い・読めない: 空)。
PlayerOptions ReadPlayerOptions(const std::filesystem::path& saveFolder);
// 書く (保存する所が空: 何もしないで true)。
bool WritePlayerOptions(const std::filesystem::path& saveFolder, const PlayerOptions& options, std::string* why = nullptr);

}  // namespace rm::game_production
