#include "rm_engine/achievements/runtime/NoticeDraw.h"

#include "base/Utf.h"
#include "core/asset/BakedImage.h"
#include "platform/Image.h"
#include "rm_engine/achievements/runtime/AchievementService.h"
#include "rm_engine/achievements/runtime/Notice.h"
#include "rm_engine/achievements/runtime/Register.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_ui/runtime/Language.h"
#include "ui/Painter.h"

#include <algorithm>
#include <map>
#include <string>

namespace rm::achievements {

namespace {

// 色 (ゲームの絵の上: どんな背景でも読めるよう、暗い下地に明るい文字)。
struct Look {
    Color back{0.06f, 0.07f, 0.10f, 0.92f};
    Color edge{0.95f, 0.78f, 0.30f, 0.85f};  // 金色の縁
    Color title{0.95f, 0.80f, 0.36f, 1};
    Color name{0.96f, 0.97f, 0.99f, 1};
    Color iconBack{0.18f, 0.20f, 0.26f, 1};
    Color star{0.95f, 0.80f, 0.36f, 1};
};
constexpr Look kLook{};

Color Faded(Color c, float alpha) { return {c.r, c.g, c.b, c.a * alpha}; }

// 「実績を解除」をゲームの言語で (エディターの Tr ではない: ゲームに入る層)。知らない言語は英語。
std::wstring UnlockedTitle(std::string_view lang) {
    const std::string_view base = game_ui::BaseLanguage(lang);
    if (game_ui::SameLanguage(base, "ja")) return L"実績を解除";
    if (game_ui::SameLanguage(lang, "zh-Hant")) return L"成就已解鎖";
    if (game_ui::SameLanguage(base, "zh")) return L"成就已解锁";
    if (game_ui::SameLanguage(base, "ko")) return L"업적 달성";
    if (game_ui::SameLanguage(base, "fr")) return L"Succès débloqué";
    if (game_ui::SameLanguage(base, "de")) return L"Erfolg freigeschaltet";
    if (game_ui::SameLanguage(base, "es")) return L"Logro desbloqueado";
    return L"Achievement unlocked";
}

class NoticeDrawer final : public game_production::ScreenDrawer {
public:
    void Draw(const game_production::ScreenDrawFrame& f) override {
        if (!f.playing || !f.services || !f.dc) return;
        const auto* s = dynamic_cast<const AchievementService*>(f.services->Find(kAchievementServiceName));
        if (!s || !(f.screen.x > 0) || !(f.screen.y > 0) || !(f.width > 0) || !(f.height > 0)) return;
        const std::string* id = s->ShownNotice();
        if (!id) return;
        const Achievement* a = FindAchievement(s->List(), *id);
        if (!a) return;
        const AchievementNotice& look = s->List().notice;
        const NoticePlace place = PlaceNotice(look.corner, f.screen, s->NoticeAge(), look.seconds);
        if (!place.visible) return;
        if (!ready_) {
            painter_.Init(f.gfx.DWrite());
            ready_ = true;
            generation_ = f.gfx.Generation();
        } else if (generation_ != f.gfx.Generation()) {
            painter_.DeviceChanged();
            pictures_.clear();
            generation_ = f.gfx.Generation();
        }
        D2D1_MATRIX_3X2_F old{};
        f.dc->GetTransform(&old);
        f.dc->SetTransform(D2D1::Matrix3x2F::Scale(f.width / f.screen.x, f.height / f.screen.y) * D2D1::Matrix3x2F::Translation(f.x, f.y) * old);
        painter_.Begin(f.dc);
        painter_.PushClip({0, 0, f.screen.x, f.screen.y});
        DrawCard(f, *a, place);
        painter_.PopClip();
        painter_.End();
        f.dc->SetTransform(old);
    }

private:
    void DrawCard(const game_production::ScreenDrawFrame& f, const Achievement& a, const NoticePlace& p) {
        const float alpha = p.alpha;
        const ui::Rect card{p.x, p.y, p.w, p.h};
        const float radius = p.h * 0.12f;
        painter_.Shadow(card, radius, Faded(Color{0, 0, 0, 0.5f}, alpha), p.h * 0.08f);
        painter_.FillRoundRect(card, radius, Faded(kLook.back, alpha));
        painter_.StrokeRoundRect(card, radius, Faded(kLook.edge, alpha), std::max(1.f, p.h * 0.02f));
        // 絵 (左の正方形)。無ければ星の印。
        const float pad = p.h * 0.14f;
        const ui::Rect icon{card.x + pad, card.y + pad, card.h - 2 * pad, card.h - 2 * pad};
        if (ID2D1Bitmap* bmp = Picture(f, a.icon)) {
            painter_.Image(bmp, icon, alpha);
        } else {
            painter_.FillRoundRect(icon, radius * 0.6f, Faded(kLook.iconBack, alpha));
            ui::TextStyle st;
            st.size = icon.h * 0.6f;
            st.color = Faded(kLook.star, alpha);
            st.h = ui::HAlign::Center;
            st.v = ui::VAlign::Center;
            painter_.Text(icon, L"★", st);
        }
        // 文: 「実績を解除」と名前 (今の言語)。
        const game_ui::GameLanguage* lang = game_ui::PlayingLanguage();
        const std::string current = lang ? lang->Current() : std::string();
        const std::vector<std::string> fallback = lang ? lang->List() : std::vector<std::string>{};
        const std::string* name = game_ui::PickText(a.name, current, fallback);
        const float tx = icon.Right() + pad;
        const float tw = std::max(0.f, card.Right() - pad - tx);
        ui::TextStyle title;
        title.size = p.h * 0.2f;
        title.color = Faded(kLook.title, alpha);
        title.v = ui::VAlign::Center;
        painter_.Text({tx, card.y + pad * 0.6f, tw, p.h * 0.34f}, UnlockedTitle(current), title);
        ui::TextStyle body;
        body.size = p.h * 0.26f;
        body.bold = true;
        body.color = Faded(kLook.name, alpha);
        body.v = ui::VAlign::Center;
        painter_.Text({tx, card.y + p.h * 0.42f, tw, p.h * 0.44f}, Utf8ToWide(name ? *name : a.id), body);
    }

    // 実績の絵 (ゲーム: 書き出しが焼いた画像・エディター: ファイルそのまま。どちらも ReadBakedImage が読む)。
    ID2D1Bitmap* Picture(const game_production::ScreenDrawFrame& f, const AssetRef& ref) {
        if (ref.Empty() || !f.asset) return nullptr;
        auto [it, fresh] = pictures_.try_emplace(ref.guid);
        if (fresh) {
            std::string why;
            const auto bytes = f.asset(ref);
            const auto baked = bytes ? asset::ReadBakedImage(*bytes, &why) : std::nullopt;
            if (baked) {
                const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(baked->picture.data()), baked->picture.size());
                if (const auto img = platform::DecodeImage(f.gfx.Wic(), data, platform::PixelOrder::PremultipliedBgra, {512, 512}, &why)) {
                    it->second = platform::BitmapFromImage(f.dc, *img);
                }
            }
        }
        return it->second.Get();
    }

    ui::Painter painter_;
    bool ready_ = false;
    uint64_t generation_ = 0;
    std::map<std::string, Microsoft::WRL::ComPtr<ID2D1Bitmap>> pictures_;
};

}  // namespace

std::unique_ptr<game_production::ScreenDrawer> CreateNoticeDrawer() { return std::make_unique<NoticeDrawer>(); }

const game_production::ScreenDrawInfo& NoticeDrawPart() {
    // (ゲーム UI (0) と切り替えの演出の後、デバッグコンソール (1000) の前)
    static const game_production::ScreenDrawInfo kDraw{900, &CreateNoticeDrawer};
    return kDraw;
}

}  // namespace rm::achievements

namespace {

// 書き出したゲームが登録するもの (生成された main が下の C の名前で呼ぶ): ランタイムの部分と、画面の上への描画。
void RegisterForGame(rm::RuntimeRegistry& registry) {
    rm::achievements::RegisterRuntime(registry);
    registry.Contribute(rm::game_production::kScreenDrawPoint, rm::achievements::NoticeDrawPart());
}

}  // namespace

RM_RUNTIME_ENTRY(rm_engine, achievements, RegisterForGame)
