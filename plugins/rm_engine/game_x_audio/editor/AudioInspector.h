#pragma once
// ゲーム制作 × 音 - インスペクターの段 (ComponentLook::panel。docs/AUDIO_MIXER.md 5 章・8 章):
//
//   音源       「ミキサーのバス」(MixerPanel.h の DrawSourceBusPanel) と、小さくなり方が「自分で描く」のときの
//              距離の曲線 (横: 距離 0 .. 聞こえなくなる距離、縦: 大きさ 0 .. 1。点をドラッグ・何も無い所をダブル
//              クリックで足す・右クリックで消す。薄い線は「現実」の形。曲線が空なら現実の形の点から描き始める)
//   音の環境   「スナップショット」をミキサー (ゲームの設定の「ミキサー」) のスナップショットの名前から選ぶ
//
// 編集はどれも部品の欄への Undo の 1 件 (reflect::SetFieldCommand。点のドラッグは押してから離すまでが 1 件)。

#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/plugin/Software.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rm::game_x_audio {

// エンティティ `entity` の型 T の部品の `nth` 番目 (無い・知らない型: null)。
template <class T>
const T* ComponentOn(const game_production::Scene& scene, int entity, size_t nth = 0) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name, nth) : nullptr;
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// 型 T の欄 `name` の番号 (無い: nullopt)。
std::optional<size_t> FieldIndexOf(const reflect::TypeDesc& type, std::string_view name);

// エンティティ `entity` の型 T の部品の `nth` 番目の欄 `field` を `before` → `after` に (Undo の 1 件。`merge` != 0: 同じ鍵の
// 間は 1 件)。部品・欄が無い・同じ値: 何もしない。
template <class T>
void SetComponentField(const game_production::ComponentPanelHost& h, int entity, size_t nth, std::string_view field, json::Value before,
                       json::Value after, std::string label, uint64_t merge = 0) {
    game_production::Scene* scene = h.scene;
    editor::SoftwareHost* host = h.host;
    const auto f = FieldIndexOf(reflect::TypeOf<T>(), field);
    if (!scene || !host || !f || before == after || !ComponentOn<T>(*scene, entity, nth)) return;
    auto resolve = [scene, entity, nth]() -> reflect::EditTarget {
        game_production::SceneEntity* e = scene->Find(entity);
        game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name, nth) : nullptr;
        return c && c->Known() ? reflect::EditTarget{c->value.Get(), &c->unknowns} : reflect::EditTarget{};
    };
    host->History().Push(std::make_unique<reflect::SetFieldCommand>(reflect::TypeOf<T>(), reflect::FieldPath{*f}, std::move(before), std::move(after),
                                                                    resolve, std::move(label), merge),
                         false);
    host->Redraw();
}

// 音源の段: ミキサーのバス + (自分で描くとき) 距離の曲線。
float SourcePanelHeight(ui::Context& c, float width);
void DrawSourcePanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& host, int entity);

// 音の環境の段: スナップショットを選ぶ。
float ZonePanelHeight(ui::Context& c, float width);
void DrawZonePanel(ui::Context& c, const ui::Rect& r, const game_production::ComponentPanelHost& host, int entity);

}  // namespace rm::game_x_audio
