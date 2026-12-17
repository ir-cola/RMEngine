// 字幕の帯 (docs/ACCESSIBILITY.md 2-c): ゲームの画面の下 (ゲームの設定で上にも) に、今の字幕を古い順に上から並べる。
// 暗い下地に白い文字 (どんな背景でも読めるように)。下地の濃さ・文字の大きさは遊ぶ人の設定。

#include "rm_engine/accessibility/runtime/SubtitleDraw.h"

#include "base/Utf.h"
#include "rm_engine/accessibility/runtime/AccessibilityService.h"
#include "rm_engine/accessibility/runtime/Register.h"
#include "rm_engine/accessibility/runtime/Subtitles.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "ui/Painter.h"

#include <algorithm>
#include <string>
#include <vector>

namespace rm::accessibility {

namespace {

class SubtitleDrawer final : public game_production::ScreenDrawer {
public:
    void Draw(const game_production::ScreenDrawFrame& f) override {
        if (!f.playing || !f.services || !f.dc) return;
        const auto* s = dynamic_cast<const AccessibilityService*>(f.services->Find(kServiceName));
        if (!s || !s->SubtitlesOn() || s->Subtitles().Lines().empty()) return;
        if (!(f.screen.x > 0) || !(f.screen.y > 0) || !(f.width > 0) || !(f.height > 0)) return;
        if (!ready_) {
            painter_.Init(f.gfx.DWrite());
            ready_ = true;
            generation_ = f.gfx.Generation();
        } else if (generation_ != f.gfx.Generation()) {
            painter_.DeviceChanged();
            generation_ = f.gfx.Generation();
        }
        D2D1_MATRIX_3X2_F old{};
        f.dc->GetTransform(&old);
        f.dc->SetTransform(D2D1::Matrix3x2F::Scale(f.width / f.screen.x, f.height / f.screen.y) * D2D1::Matrix3x2F::Translation(f.x, f.y) * old);
        painter_.Begin(f.dc);
        painter_.PushClip({0, 0, f.screen.x, f.screen.y});
        const SubtitleLook look = s->Look();
        const float size = SubtitleTextSize(f.screen.y, look.size);
        const float pad = size * 0.35f, gap = size * 0.25f;
        const float maxW = std::max(f.screen.x * kSubtitleWidthShare - 2 * pad, size);
        // (行の高さを先に測る: 帯は下から積む・上の帯は上から)
        struct Row {
            std::wstring text;
            float w = 0, h = 0, alpha = 1;
        };
        std::vector<Row> rows;
        float total = 0;
        for (const Subtitle& line : s->Subtitles().Lines()) {
            Row r;
            r.text = Utf8ToWide(SubtitleText(line, look.speaker));
            r.w = std::min(painter_.TextWidth(r.text, size), maxW);
            r.h = painter_.TextHeight(r.text, size, maxW);
            r.alpha = SubtitleAlpha(line);
            total += r.h + 2 * pad + (rows.empty() ? 0 : gap);
            rows.push_back(std::move(r));
        }
        const float margin = f.screen.y * kSubtitleMarginShare;
        float y = look.top ? margin : f.screen.y - margin - total;
        for (const Row& r : rows) {
            const ui::Rect box{(f.screen.x - r.w) * 0.5f - pad, y, r.w + 2 * pad, r.h + 2 * pad};
            if (look.background > 0) painter_.FillRoundRect(box, pad * 0.6f, Color{0, 0, 0, look.background * r.alpha});
            ui::TextStyle st;
            st.size = size;
            st.color = Color{1, 1, 1, r.alpha};
            st.h = ui::HAlign::Center;
            st.wrap = true;
            st.ellipsis = false;
            painter_.Text({box.x + pad, box.y + pad, r.w, r.h}, r.text, st);
            y += box.h + gap;
        }
        painter_.PopClip();
        painter_.End();
        f.dc->SetTransform(old);
    }

private:
    ui::Painter painter_;
    bool ready_ = false;
    uint64_t generation_ = 0;
};

}  // namespace

std::unique_ptr<game_production::ScreenDrawer> CreateSubtitleDrawer() { return std::make_unique<SubtitleDrawer>(); }

const game_production::ScreenDrawInfo& SubtitleDrawPart() {
    // (ゲーム UI (0)・切り替えの演出の後、デバッグコンソール (1000) の前)
    static const game_production::ScreenDrawInfo kDraw{900, &CreateSubtitleDrawer};
    return kDraw;
}

}  // namespace rm::accessibility

namespace {

// 書き出したゲームが登録するもの (生成された main が下の C の名前で呼ぶ): ランタイムの部分と、字幕の帯 (エディターでは
// editor/Connector.cpp が出す)。
void RegisterForGame(rm::RuntimeRegistry& registry) {
    rm::accessibility::RegisterRuntime(registry);
    registry.Contribute(rm::game_production::kScreenDrawPoint, rm::accessibility::SubtitleDrawPart());
}

}  // namespace

RM_RUNTIME_ENTRY(rm_engine, accessibility, RegisterForGame)
