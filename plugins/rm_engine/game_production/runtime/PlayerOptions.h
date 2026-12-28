#pragma once
// 遊ぶ人の設定 (docs/ACCESSIBILITY.md 2-a): セーブの所 (input.json・language.json の隣) の options.json。
//
//   { "kind": "rm_engine.player_options", "format": 1,
//     "groups": { "accessibility": { "shake": 50 }, "graphics": { … } } }
//
// 中身の組はプラグインが口 kPlayerOptionPoint に差し出す (PlayerOptionGroup: 名前と RM_STRUCT の型と、ゲームの設定の既定の値)。
// アクセシビリティは "accessibility" (AccessibilityOptions)、3D の画質は "graphics" (game_x_3d の GraphicsOptions。docs/LOD.md 2-d)。
// ファイルに書くのは**ゲームの既定と違う値だけ** (ゲームを直して既定を変えたら、遊ぶ人が変えていない値はそれに付いていく)。
// 入っていないプラグインの組・知らないキーは捨てずに書き戻す (憲法 6)。
//
// 持つのは ScriptWorld::options (ホストが Play / ゲームの始めに Start → Load)。スクリプトは rm::Options (sdk/RMOptions.h)。
// 値を効かせるのは差し出したプラグイン (Version が変わったら読み直す)。

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "core/reflect/Object.h"
#include "rm_engine/game_production/runtime/GameSettings.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

// RuntimeRegistry の口: 項目は PlayerOptionGroup (static)。
inline constexpr char kPlayerOptionPoint[] = "rm_engine.game_production.player_option";
struct PlayerOptionGroup {
    const char* name = "";                          // options.json の groups のキー ("accessibility")
    const reflect::TypeDesc& (*type)() = nullptr;   // 値の型 (RM_STRUCT)
    // ゲームの設定の既定の値 (type の値を指す)。null: 型の既定のまま。
    const void* (*defaults)(const GameSettings& settings) = nullptr;
};
std::vector<const PlayerOptionGroup*> PlayerOptionGroups(const RuntimeRegistry& registry);

inline constexpr char kPlayerOptionsKind[] = "rm_engine.player_options";
inline constexpr int kPlayerOptionsFormat = 1;
inline constexpr wchar_t kPlayerOptionsFileName[] = L"options.json";  // セーブの所の

class PlayerOptions {
public:
    // 組を用意する: どの値もゲームの既定 (settings: null なら型の既定)。前の値・読んだ物は捨てる。
    void Start(std::vector<const PlayerOptionGroup*> groups, const GameSettings* settings);
    // options.json の中身を既定の上に重ねる。false: 壊れている・新しい版 (*why。値は既定のまま)。
    bool Read(std::string_view text, std::string* why = nullptr);
    // options.json の中身: 既定と違う値だけと、知らない組・キー。
    std::string Write() const;

    // その組の値 (無い組: null)。
    void* Find(std::string_view group);
    const void* Find(std::string_view group) const;
    const reflect::TypeDesc* TypeOf(std::string_view group) const;
    template <class T>
    const T* Get() const {
        for (const Group& g : groups_) {
            if (g.value.Type() == &reflect::TypeOf<T>()) return static_cast<const T*>(g.value.Get());
        }
        return nullptr;
    }

    // 1 つの欄 (スクリプト: 型を知らないので JSON の値で)。nullopt: 組か欄が無い。
    std::optional<json::Value> Field(std::string_view group, std::string_view field) const;
    // 欄を変える (型の範囲に収める)。false: 組か欄が無い。値が変わったら Version を進める。
    bool SetField(std::string_view group, std::string_view field, const json::Value& v);
    // 組の値をゲームの既定に戻す ("": 全部の組)。false: その組が無い。
    bool Reset(std::string_view group = {});

    // 値が変わるたびに 1 増える (Start・Read・SetField・Reset)。効かせる側は前に見た数と比べる。
    uint64_t Version() const { return version_; }
    bool Empty() const { return groups_.empty(); }
    const GameSettings* Settings() const { return settings_; }  // Start に渡された物

private:
    struct Group {
        const PlayerOptionGroup* info = nullptr;
        reflect::Object value;
        reflect::Unknowns unknowns;  // 組の中の知らないキー
        json::Value defaults;        // ゲームの既定 (reflect::Save の形。Write が比べる)
    };
    Group* FindGroup(std::string_view name);
    const Group* FindGroup(std::string_view name) const;
    void ToDefaults(Group& g);

    std::vector<Group> groups_;
    const GameSettings* settings_ = nullptr;
    json::Value others_;  // 知らない組 (入っていないプラグインの物)。そのまま書き戻す
    json::Value extra_;   // 一番上の知らないキー
    uint64_t version_ = 0;
};

// <folder>/options.json を読む (無い: true で既定のまま)。壊れている: false と *why。
bool LoadPlayerOptions(PlayerOptions& options, const std::filesystem::path& folder, std::string* why = nullptr);
bool SavePlayerOptions(const PlayerOptions& options, const std::filesystem::path& folder, std::string* why = nullptr);

}  // namespace rm::game_production
