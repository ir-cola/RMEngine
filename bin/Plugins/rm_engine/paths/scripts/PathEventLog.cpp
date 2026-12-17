// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 道)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "PathEventLog.h"

#include <format>

namespace rm::path {

void PathEventLog::OnEvent(rm::Entity self, const rm::Event& e) {
    if (!enabled) return;
    if (e.entity.Valid()) {
        rm::Log::Info(std::format("道のイベント: 「{}」に「{}」が届きました (「{}」の点 {})", self.Name(), e.name, e.entity.Name(), e.number));
    } else {
        rm::Log::Info(std::format("道のイベント: 「{}」に「{}」が届きました", self.Name(), e.name));
    }
}

}  // namespace rm::path
