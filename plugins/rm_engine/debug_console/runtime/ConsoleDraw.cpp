#include "rm_engine/debug_console/runtime/ConsoleDraw.h"

#include "base/Utf.h"
#include "rm_engine/debug_console/runtime/ConsoleLayout.h"
#include "rm_engine/debug_console/runtime/ConsoleService.h"
#include "rm_engine/debug_console/runtime/Register.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "ui/Painter.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

namespace rm::debug_console {

namespace {

// 色 (ゲームの絵の上: どんな背景でも読めるよう、暗い下地に明るい文字)。
struct Look {
    Color back{0.03f, 0.04f, 0.06f, 0.84f};
    Color inputBack{0.10f, 0.12f, 0.16f, 0.96f};
    Color inputEdge{0.35f, 0.55f, 0.85f, 0.9f};
    Color info{0.88f, 0.90f, 0.93f, 1};
    Color warn{1.00f, 0.82f, 0.35f, 1};
    Color error{1.00f, 0.47f, 0.43f, 1};
    Color input{0.55f, 0.80f, 1.00f, 1};
    Color reply{0.74f, 0.92f, 0.78f, 1};
    Color dim{0.60f, 0.64f, 0.70f, 1};
    Color caret{1, 1, 1, 1};
    Color selection{0.30f, 0.50f, 0.90f, 0.55f};
    Color shade{0, 0, 0, 0.55f};  // 閉じているときの行の下地
};
constexpr Look kLook{};

Color ColorOf(LineKind kind) {
    switch (kind) {
    case LineKind::Warn: return kLook.warn;
    case LineKind::Error:
    case LineKind::Fail: return kLook.error;
    case LineKind::Input: return kLook.input;
    case LineKind::Reply: return kLook.reply;
    case LineKind::Info: break;
    }
    return kLook.info;
}

Color Faded(Color c, float alpha) { return {c.r, c.g, c.b, c.a * alpha}; }

class ConsoleDrawer final : public game_production::ScreenDrawer {
public:
    void Draw(const game_production::ScreenDrawFrame& f) override {
        if (!f.playing || !f.services || !f.dc) return;
        const auto* s = dynamic_cast<const ConsoleService*>(f.services->Find(kConsoleServiceName));
        if (!s || !(f.screen.x > 0) || !(f.screen.y > 0) || !(f.width > 0) || !(f.height > 0)) return;
        if (!ready_) {
            painter_.Init(f.gfx.DWrite(), L"Consolas");  // (日本語は DirectWrite が別の字体で出す)
            ready_ = true;
            generation_ = f.gfx.Generation();
        } else if (generation_ != f.gfx.Generation()) {
            painter_.DeviceChanged();
            generation_ = f.gfx.Generation();
        }
        D2D1_MATRIX_3X2_F old{};
        f.dc->GetTransform(&old);
        f.dc->SetTransform(D2D1::Matrix3x2F::Scale(f.width / f.screen.x, f.height / f.screen.y) * D2D1::Matrix3x2F::Translation(f.x, f.y) *
                           old);
        painter_.Begin(f.dc);
        painter_.PushClip({0, 0, f.screen.x, f.screen.y});
        if (s->IsOpen()) {
            DrawOpen(*s, f.screen);
        } else {
            DrawRecent(*s, f.screen);
        }
        if (s->ShowFps()) DrawFps(*s, f.screen);
        painter_.End();
        f.dc->SetTransform(old);
    }

private:
    ui::TextStyle Style(Color color) const {
        ui::TextStyle st;
        st.size = kTextSize;
        st.color = color;
        return st;
    }

    void DrawOpen(const ConsoleService& s, Vec2 screen) {
        const ConsoleLayout l = LayoutFor(screen);
        const Console& c = s.GetConsole();
        painter_.FillRect(l.panel, kLook.back);
        // ログ: 一番下 (scroll 行さかのぼった所) から上へ
        std::vector<const ConsoleLine*> shown;
        for (const ConsoleLine& line : c.Lines()) {
            if (c.Shown(line)) shown.push_back(&line);
        }
        const size_t skip = std::min(s.Scroll(), shown.size());
        for (size_t r = 0; r < l.rows && r + skip < shown.size(); ++r) {
            const ConsoleLine& line = *shown[shown.size() - 1 - skip - r];
            const ui::Rect at{l.log.x, l.log.Bottom() - static_cast<float>(r + 1) * kLineHeight, l.log.w, kLineHeight};
            painter_.Text(at, Utf8ToWide(line.text), Style(ColorOf(line.kind)));
        }
        // 右上: 前の行を見ている・絞っている
        std::wstring note;
        if (skip > 0) note = std::format(L"▲ {}", skip);
        if (c.FilterLevel() != LogFilter::All || !c.FilterText().empty()) {
            if (!note.empty()) note += L"   ";
            note += L"filter";
            if (c.FilterLevel() == LogFilter::Warn) note += L" warn";
            if (c.FilterLevel() == LogFilter::Error) note += L" error";
            if (!c.FilterText().empty()) note += L" \"" + Utf8ToWide(c.FilterText()) + L"\"";
        }
        if (!note.empty()) {
            ui::TextStyle st = Style(kLook.dim);
            st.h = ui::HAlign::Right;
            painter_.Text({l.log.x, l.panel.y + 2, l.log.w, kLineHeight}, note, st);
        }
        DrawInput(s, l.input);
    }

    void DrawInput(const ConsoleService& s, const ui::Rect& box) {
        painter_.FillRoundRect(box, 4, kLook.inputBack);
        painter_.StrokeRoundRect(box, 4, kLook.inputEdge);
        const float promptW = painter_.TextWidth(L"> ", kTextSize);
        painter_.Text({box.x + 8, box.y, promptW + 2, box.h}, L">", Style(kLook.input));
        const ui::Rect area{box.x + 8 + promptW, box.y, std::max(0.f, box.w - 16 - promptW), box.h};
        const ui::TextEdit& e = s.Edit();
        // 変換中の文字はキャレットの所に入れて見せる (下線)
        std::wstring text = e.Text();
        const std::wstring& ime = s.Composition();
        const size_t caret = std::min(e.Caret(), text.size());
        text.insert(caret, ime);
        const float caretX = painter_.CaretX(text, caret + ime.size(), kTextSize);
        const float shift = std::max(0.f, caretX - (area.w - 4));  // (長い行: キャレットが見えるように左へずらす)
        painter_.PushClip(area);
        if (e.HasSelection() && ime.empty()) {
            const float a = painter_.CaretX(text, e.SelStart(), kTextSize), b = painter_.CaretX(text, e.SelEnd(), kTextSize);
            painter_.FillRect({area.x + a - shift, area.y + 4, b - a, area.h - 8}, kLook.selection);
        }
        ui::TextStyle st = Style(kLook.info);
        st.ellipsis = false;
        painter_.Text({area.x - shift, area.y, std::max(area.w + shift, painter_.TextWidth(text, kTextSize) + 4), area.h}, text, st);
        if (!ime.empty()) {
            const float a = painter_.CaretX(text, caret, kTextSize), b = painter_.CaretX(text, caret + ime.size(), kTextSize);
            painter_.Line(area.x + a - shift, area.Bottom() - 5, area.x + b - shift, area.Bottom() - 5, kLook.info);
        }
        // キャレット (0.5 秒ごとに点滅)
        if (std::fmod(s.Clock(), 1.0) < 0.5) {
            const float x = area.x + caretX - shift;
            painter_.Line(x, area.y + 5, x, area.Bottom() - 5, kLook.caret, 1.5f);
        }
        painter_.PopClip();
    }

    // 閉じているとき: 新しい行だけを下に、少しの間 (終わりに薄くなる)。
    void DrawRecent(const ConsoleService& s, Vec2 screen) {
        const Console& c = s.GetConsole();
        const double now = s.Clock();
        float y = screen.y - kMargin;
        size_t drawn = 0;
        for (auto it = c.Lines().rbegin(); it != c.Lines().rend() && drawn < kClosedRows; ++it) {
            const double age = now - it->time;
            if (age >= kClosedSeconds) break;  // (それより前の行はもっと古い)
            if (!c.Shown(*it)) continue;
            const float alpha = static_cast<float>(std::clamp((kClosedSeconds - age) / kFadeSeconds, 0.0, 1.0));
            const std::wstring text = Utf8ToWide(it->text);
            const float w = std::min(painter_.TextWidth(text, kTextSize) + 12, screen.x - 2 * kMargin);
            y -= kLineHeight;
            painter_.FillRoundRect({kMargin, y, w, kLineHeight}, 3, Faded(kLook.shade, alpha));
            painter_.Text({kMargin + 6, y, w - 8, kLineHeight}, text, Style(Faded(ColorOf(it->kind), alpha)));
            ++drawn;
        }
    }

    void DrawFps(const ConsoleService& s, Vec2 screen) {
        const std::wstring text = std::format(L"FPS {:.0f}", s.Fps());
        const float w = painter_.TextWidth(text, kTextSize) + 16;
        const ui::Rect box{screen.x - kMargin - w, kMargin, w, kInputHeight};
        painter_.FillRoundRect(box, 4, kLook.back);
        ui::TextStyle st = Style(kLook.reply);
        st.h = ui::HAlign::Center;
        painter_.Text(box, text, st);
    }

    ui::Painter painter_;
    bool ready_ = false;
    uint64_t generation_ = 0;
};

}  // namespace

std::unique_ptr<game_production::ScreenDrawer> CreateConsoleDrawer() { return std::make_unique<ConsoleDrawer>(); }

const game_production::ScreenDrawInfo& ConsoleDrawPart() {
    // (ゲーム UI (0) と切り替えの演出の後: 一番上に)
    static const game_production::ScreenDrawInfo kDraw{1000, &CreateConsoleDrawer};
    return kDraw;
}

}  // namespace rm::debug_console

namespace {

// 書き出したゲームが登録するもの (生成された main が下の C の名前で呼ぶ): ランタイムの部分と、画面の上への描画。
void RegisterForGame(rm::RuntimeRegistry& registry) {
    rm::debug_console::RegisterRuntime(registry);
    registry.Contribute(rm::game_production::kScreenDrawPoint, rm::debug_console::ConsoleDrawPart());
}

}  // namespace

RM_RUNTIME_ENTRY(rm_engine, debug_console, RegisterForGame)
