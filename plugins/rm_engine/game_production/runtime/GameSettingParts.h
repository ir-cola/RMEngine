#pragma once
// ゲームの設定にプラグインが足す欄 (2026-12-17: ドット絵の「ドットの画面」から)。シーンの設定 (SceneSettingInfo) の
// ゲーム全体の版: 出ている型ごとにゲームが 1 つずつ持ち (変えるまでは既定値)、ゲームの設定のファイルの "parts" に
// 保存される (書き出したゲームの game.json にも)。ゲームの設定の窓の「ゲーム設定」のタブに、型ごとの見出しで出る。
// 今出ていない型 (そのプラグインが無い) は読んだまま持ち、変えずに書き戻す (憲法 6)。
//
//   // プラグインのランタイム側 (runtime/Register.cpp) で:
//   static const game_production::GameSettingInfo kScreen{&reflect::TypeOf<PixelScreen>, "2d"};
//   registry.Contribute(game_production::kGameSettingPoint, kScreen);
//   // 読む側 (GameSettings があればどこでも):
//   if (const PixelScreen* s = settings.parts.Get<PixelScreen>()) ...
//
// 保存と読み込みは SaveGameSettings / LoadGameSettings (GameSettings.h) を通す (reflect::Save だけでは "parts" が入らない)。

#include "rm_engine/game_production/runtime/Components.h"

#include <span>
#include <string_view>
#include <vector>

namespace rm::game_production {

// PluginRegistry の口: 中身は GameSettingInfo (static)。
inline constexpr char kGameSettingPoint[] = "rm_engine.game_production.game_setting";

struct GameSettingInfo {
    const reflect::TypeDesc& (*type)();
    // それが対象のゲームの空間 (SceneViewInfo::space、例 "2d")。ゲームの設定の窓は、その空間のゲームでだけ出す
    // (どちらでも保持され、保存される)。null: どの空間でも。
    const char* space = nullptr;
};

// ゲームの設定の欄の型 (GameSettingInfo)。それぞれ 1 回だけ、出された順。
std::vector<const reflect::TypeDesc*> GameSettingTypes(const RuntimeRegistry& registry);

class GameSettingParts {
public:
    // 出ている型。読んだまま持っていた物が今は分かるかもしれないので、読み直す。足りない型は既定値で足す。
    void SetTypes(std::vector<const reflect::TypeDesc*> types);
    const std::vector<const reflect::TypeDesc*>& Types() const { return types_; }

    // ファイルの "parts" ([{"type": …, "data": {…}}, …]。無い・配列でない: 全部既定値)。
    void Load(const json::Value& list, reflect::Warnings* warnings);
    // "parts" に書くもの。持っている物が無ければ null (キーを書かない)。
    json::Value Save() const;

    const std::vector<Component>& All() const { return parts_; }
    std::vector<Component>& All() { return parts_; }  // (値を変えるため。足す・消すのは SetTypes / Load だけ)
    Component* Find(std::string_view type);
    const Component* Find(std::string_view type) const;
    template <class T>
    T* Get() {
        Component* c = Find(reflect::TypeOf<T>().name);
        return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
    }
    template <class T>
    const T* Get() const {
        const Component* c = Find(reflect::TypeOf<T>().name);
        return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
    }
    // どれも既定値 (読んだまま持つ物も無い): 新しいプロジェクトのまま。
    bool AllDefault() const;

private:
    void AddMissing();

    std::vector<const reflect::TypeDesc*> types_;
    std::vector<Component> parts_;
};

// `parts` のうち既定値から変えた物を出しているプラグインを `out` に足す (まだ無いものだけ)。プロジェクトが使う
// プラグインの記録と、書き出したゲームがリンクする物 (シーンの設定の PluginsWithChangedSettings と同じ考え)。
void PluginsWithChangedGameSettings(const GameSettingParts& parts, const std::vector<Contributed<GameSettingInfo>>& offered, std::vector<PluginId>& out);

}  // namespace rm::game_production
