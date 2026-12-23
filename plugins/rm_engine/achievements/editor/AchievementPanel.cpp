#include "rm_engine/achievements/editor/AchievementPanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/asset/AssetIndex.h"
#include "core/reflect/Data.h"
#include "core/reflect/FieldCommand.h"
#include "editor/assets/AssetContentCommand.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/project/Project.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Image.h"
#include "platform/Shell.h"
#include "rm_engine/achievements/runtime/Achievements.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_ui/editor/TextTablePanel.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rm::achievements {

namespace {

namespace fs = std::filesystem;
namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using game_production::SceneViewHost;
using game_ui::TextInLanguage;
using ui::Rect;

constexpr float kPad = 8, kRow = 30, kBar = 28, kGap = 6;
constexpr float kIndexW = 34, kIconW = 56, kToolsW = 3 * 26, kLabelW = 64;

const wchar_t* const kCornerLabels[] = {TrKey(L"右下"), TrKey(L"左下"), TrKey(L"右上"), TrKey(L"左上"), TrKey(L"上の真ん中")};

void Label(ui::Context& c, const Rect& r, const std::wstring& text, ui::Color color, bool bold = false) {
    ui::TextStyle ts;
    ts.color = color;
    ts.bold = bold;
    ts.v = ui::VAlign::Center;
    c.P().Text(r, text, ts);
}

void Note(ui::Context& c, const Rect& r, const std::wstring& text, ui::Color color = theme::TextDim) {
    ui::TextStyle ts;
    ts.wrap = true;
    ts.color = color;
    ts.v = ui::VAlign::Top;
    c.P().Text(r, text, ts);
}

// UNIX 秒 → この PC の日時 ("2026-12-17 10:30")。
std::wstring When(int64_t unix) {
    const std::time_t t = static_cast<std::time_t>(unix);
    std::tm tm{};
    if (localtime_s(&tm, &t) != 0) return {};
    return std::format(L"{:04}-{:02}-{:02} {:02}:{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

// 開いているメニューが何を選ぶか。
enum class MenuFor { None, Language, Corner, Icon, IconLocked };

class AchievementPanel final : public game_production::SceneView {
public:
    void Draw(ui::Context& c, const Rect& r, SceneViewHost& host) override {
        if (r.w < 160 || r.h < 100) return;
        host_ = &host.host;
        ref_ = host.settings ? host.settings->achievements : AssetRef{};
        langs_ = host.settings && !host.settings->language.list.empty() ? host.settings->language.list : std::vector<std::string>{"ja"};
        if (lang_ >= langs_.size()) lang_ = 0;
        const Rect inner{r.x + kPad, r.y + kPad, r.w - 2 * kPad, r.h - 2 * kPad};
        if (ref_.Empty() || host_->AssetFile(ref_).empty()) {
            DrawEmpty(c, inner, host);
            return;
        }
        Load();
        if (!list_) {
            Note(c, {inner.x, inner.y, inner.w, 60}, TrF(L"実績の一覧のファイルを読めません: {}", Utf8ToWide(loadError_)), theme::Danger);
            return;
        }
        ReadRecord();
        ScanImages();

        // 上の帯: 書く言語・ファイル・＋ 実績。
        const Rect top{inner.x, inner.y, inner.w, kBar};
        Label(c, {top.x, top.y, 70, top.h}, Tr(L"書く言語"), theme::TextDim);
        if (w::ComboBox(c, "ach.lang", {top.x + 70, top.y, 160, top.h}, game_ui::LanguageLabel(langs_[lang_])).clicked) Open(MenuFor::Language, top.x + 70, top.Bottom() + 2, 0);
        Label(c, {top.x + 240, top.y, std::max(0.f, top.w - 400), top.h}, host_->AssetFile(ref_).filename().wstring(), theme::TextFaint);
        const std::wstring add = Tr(L"＋ 実績");
        const float addW = w::ButtonWidth(c, add);
        if (w::Button(c, "ach.add", {top.Right() - addW, top.y, addW, top.h}, add, w::ButtonKind::Secondary)) AddAchievement();

        // 知らせの設定。
        float y = top.Bottom() + 6;
        DrawNotice(c, {inner.x, y, inner.w, kRow});
        y += kRow + 2;
        // 記録 (この PC のエディターの Play)。
        DrawRecordBar(c, {inner.x, y, inner.w, kRow});
        y += kRow + 4;
        w::Separator(c, inner.x, y, inner.w);
        y += 4;

        // 実績の行。
        const Rect view{inner.x, y, inner.w, std::max(0.f, inner.Bottom() - y)};
        const auto problems = CheckAchievementList(*list_);
        const float contentH = ContentHeight(problems);
        const float scroll = w::BeginScroll(c, "ach.rows", view, contentH);
        c.PushClip(view);
        float ry = view.y - scroll;
        for (size_t i = 0; i < list_->achievements.size(); ++i) {
            const Achievement a = list_->achievements[i];  // (編集で中身が変わっても、この行を描き終えるまで同じ物)
            std::vector<std::wstring> mine;
            for (const ListProblem& p : problems) {
                if (p.row == static_cast<int>(i)) mine.push_back(Utf8ToWide(p.text));
            }
            const float h = BlockHeight(mine.size());
            if (ry + h >= view.y && ry <= view.Bottom()) DrawAchievement(c, view, ry, i, a, mine);
            ry += h;
        }
        if (list_->achievements.empty()) Note(c, {view.x + kIndexW, ry + 8, view.w - kIndexW, 60}, Tr(L"まだ実績がありません。「＋ 実績」で足します"));
        c.PopClip();
        w::EndScroll(c, "ach.rows", view, contentH);
        Menus(c);
    }

private:
    // --- 一覧が無いとき -----------------------------------------------------------------------------

    void DrawEmpty(ui::Context& c, const Rect& r, SceneViewHost& host) {
        Note(c, {r.x, r.y, r.w, 90},
             Tr(L"このゲームにはまだ実績の一覧がありません。作ると Assets/Achievements.rmachievements に見本の 2 つ (解除だけ・進み具合つき) が入り、ゲームの設定の「実績の一覧」に選ばれます。スクリプトは rm::Achievements::Unlock(\"ID\") で取ります"));
        const std::wstring make = Tr(L"実績の一覧を作る");
        const float mw = w::ButtonWidth(c, make);
        const bool can = !host.playing && host.settings;
        if (w::Button(c, "ach.create", {r.x, r.y + 96, mw, 30}, make, w::ButtonKind::Primary, can)) CreateList(host);
        const std::wstring open = Tr(L"ゲームの設定を開く");
        if (host.openSettings && w::Button(c, "ach.settings", {r.x + mw + 8, r.y + 96, w::ButtonWidth(c, open), 30}, open)) host.openSettings();
        if (host.playing) Note(c, {r.x, r.y + 134, r.w, 40}, Tr(L"Play 中は作れません"));
    }

    // Assets/Achievements.rmachievements を作り (もうあればそれを使う)、ゲームの設定の「実績の一覧」に入れる (Undo の 1 件。ファイルは残る)。
    void CreateList(SceneViewHost& host) {
        if (!host.settings) return;
        const fs::path file = host.host.GetProject().AssetsDir() / L"Achievements.rmachievements";
        std::error_code ec;
        if (!fs::exists(file, ec)) {
            fs::create_directories(file.parent_path(), ec);
            std::string err;
            if (!platform::WriteFileAtomic(file, WriteAchievementList(SampleAchievementList()), &err)) {
                log::Error("実績の一覧を作れません ({}): {}", PathToUtf8(file.wstring()), err);
                return;
            }
        }
        const AssetRef ref = host.host.AssetOf(file);
        if (ref.Empty()) {
            log::Warn("実績の一覧を作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
            return;
        }
        // ゲームの設定はゲーム制作のもの (このパネルには読むだけで渡る)。文字の表のパネルと同じく、ゲームの設定の窓と同じ SetFieldCommand で。
        auto* settings = const_cast<game_production::GameSettings*>(host.settings);
        const reflect::TypeDesc& type = reflect::TypeOf<game_production::GameSettings>();
        for (size_t f = 0; f < type.fields.size(); ++f) {
            if (std::string_view(type.fields[f].name) != "achievements") continue;
            host.host.History().Push(std::make_unique<reflect::SetFieldCommand>(type, reflect::FieldPath{f}, json::Value(settings->achievements.guid), json::Value(ref.guid),
                                                                               [settings] { return reflect::EditTarget{settings, nullptr}; }, "実績の一覧を作る"),
                                     false);
        }
        log::Info("実績の一覧を作りました: {}", PathToUtf8(file.wstring()));
    }

    // --- ファイル -----------------------------------------------------------------------------------

    void Load() {
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) {
            list_.reset();
            loadError_ = TrU8("ファイルが見つかりません");
            return;
        }
        if (list_ && *bytes == bytes_ && loadedRef_ == ref_) return;
        bytes_ = *bytes;
        loadedRef_ = ref_;
        std::string err;
        auto l = ReadAchievementList(*bytes, &err);
        if (!l) {
            list_.reset();
            loadError_ = err;
            return;
        }
        list_ = std::move(*l);
    }

    // 一覧のファイルを変える (Undo の 1 件。`merge` != 0: 同じ鍵の間は 1 件)。`change` が false: 何もしない。
    void Edit(std::string label, uint64_t merge, const std::function<bool(AchievementList&)>& change) {
        if (!host_ || ref_.Empty()) return;
        const auto bytes = host_->AssetContent(ref_);
        if (!bytes) return;
        reflect::Unknowns unknowns;
        std::string err;
        auto l = ReadAchievementList(*bytes, &err, &unknowns);
        if (!l) {
            log::Warn("実績の一覧を読めないので、変えられません: {}", err);
            return;
        }
        if (!change(*l)) return;
        std::string after = WriteAchievementList(*l, &unknowns);
        if (after == *bytes) return;
        host_->History().Push(std::make_unique<editor::AssetContentCommand>(*host_, ref_, *bytes, std::move(after), std::move(label), merge), false);
        Load();
    }

    uint64_t Gesture(ui::Context& c, const std::string& key) {
        const ui::Id id = c.MakeId(key);
        if (held_ != id || c.Focused() != id) {
            held_ = id;
            ++gesture_;
        }
        const uint64_t k = editor::AssetContentCommand::MergeKey(key) ^ (gesture_ * 0x9E3779B97F4A7C15ull);
        return k == 0 ? 1 : k;
    }

    // i 番目の実績を変える 1 件。
    void EditRow(size_t i, std::string label, uint64_t merge, const std::function<void(Achievement&)>& change) {
        Edit(std::move(label), merge, [&](AchievementList& l) {
            if (i >= l.achievements.size()) return false;
            change(l.achievements[i]);
            return true;
        });
    }

    void Field(ui::Context& c, const std::string& id, const Rect& r, std::string value, const std::wstring& placeholder, size_t i,
               const std::function<void(Achievement&, const std::string&)>& apply) {
        if (r.w < 12) return;
        if (!w::TextField(c, id, r, value, placeholder)) return;
        EditRow(i, TrU8("実績を変更"), Gesture(c, id), [&](Achievement& a) { apply(a, value); });
    }

    void TextsField(ui::Context& c, const std::string& id, const Rect& r, const std::vector<TextInLanguage>& texts, size_t i,
                    std::vector<TextInLanguage> Achievement::*member) {
        const std::string& lang = langs_[lang_];
        const std::string* now = game_ui::TextFor(texts, lang);
        std::wstring placeholder = Tr(L"(未訳)");
        if (const std::string* other = game_ui::PickText(texts, lang, langs_); other && (!now || now->empty())) placeholder = Utf8ToWide(*other);
        Field(c, id, r, now ? *now : std::string(), placeholder, i, [&](Achievement& a, const std::string& v) { game_ui::SetTextFor(a.*member, lang, v); });
    }

    void AddAchievement() {
        Edit(TrU8("実績を足す"), 0, [](AchievementList& l) {
            Achievement a;
            for (int n = static_cast<int>(l.achievements.size()) + 1; n < 100000; ++n) {
                a.id = std::format("achievement_{}", n);
                if (!FindAchievement(l, a.id)) break;
            }
            l.achievements.push_back(std::move(a));
            return true;
        });
    }

    void Move(size_t i, int by) {
        Edit(TrU8("実績を動かす"), 0, [i, by](AchievementList& l) {
            const size_t j = by < 0 ? i - 1 : i + 1;
            if (i >= l.achievements.size() || j >= l.achievements.size()) return false;
            std::swap(l.achievements[i], l.achievements[j]);
            return true;
        });
    }

    // --- 知らせ -------------------------------------------------------------------------------------

    void DrawNotice(ui::Context& c, const Rect& r) {
        const AchievementNotice n = list_->notice;
        float x = r.x;
        Label(c, {x, r.y, kLabelW, r.h}, Tr(L"知らせ"), theme::TextDim, true);
        x += kLabelW;
        bool show = n.show;
        const std::wstring showLabel = Tr(L"知らせを出す");
        const float showW = w::ButtonWidth(c, showLabel) + 16;
        if (w::Checkbox(c, "ach.n.show", {x, r.y + 3, showW, r.h - 6}, show, showLabel)) {
            Edit(TrU8("実績の知らせを変更"), 0, [show](AchievementList& l) {
                l.notice.show = show;
                return true;
            });
        }
        x += showW + kGap;
        if (!n.show) return;
        if (w::ComboBox(c, "ach.n.corner", {x, r.y + 3, 130, r.h - 6}, Tr(kCornerLabels[static_cast<int>(n.corner)])).clicked) Open(MenuFor::Corner, x, r.Bottom(), 0);
        x += 130 + kGap;
        float seconds = n.seconds;
        if (w::NumberField(c, "ach.n.seconds", {x, r.y + 3, 56, r.h - 6}, seconds, 1, 10, secondsText_)) {
            Edit(TrU8("実績の知らせを変更"), Gesture(c, "ach.n.seconds"), [seconds](AchievementList& l) {
                l.notice.seconds = seconds;
                return true;
            });
        }
        x += 56 + 4;
        Label(c, {x, r.y, 24, r.h}, Tr(L"秒"), theme::TextDim);
        x += 24 + kGap;
        bool hide = n.hideWhenOutside;
        if (w::Checkbox(c, "ach.n.outside", {x, r.y + 3, std::max(0.f, r.Right() - x), r.h - 6}, hide, Tr(L"外の知らせがあれば出さない"))) {
            Edit(TrU8("実績の知らせを変更"), 0, [hide](AchievementList& l) {
                l.notice.hideWhenOutside = hide;
                return true;
            });
        }
    }

    // --- 記録 (エディターの Play) -------------------------------------------------------------------

    fs::path RecordFile() const { return game_production::ProjectSaveFolder(host_->GetProject().Root()) / kStateFileName; }

    // 記録のファイルを読む (変わったときだけ)。
    void ReadRecord() {
        const fs::path file = RecordFile();
        std::error_code ec;
        const auto when = fs::exists(file, ec) ? fs::last_write_time(file, ec) : fs::file_time_type{};
        if (recordRead_ && when == recordTime_) return;
        recordRead_ = true;
        recordTime_ = when;
        record_ = {};
        if (when == fs::file_time_type{}) return;
        std::string why;
        const auto bytes = platform::ReadFileBytes(file, &why);
        if (const auto s = bytes ? ReadAchievementState(*bytes, &why) : std::nullopt) record_ = *s;
    }

    // 記録を書く (遊んだ結果なので Undo に積まない。Play 中ならゲームがすぐ読み直す)。
    void WriteRecord() {
        const fs::path file = RecordFile();
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        std::string why;
        if (!platform::WriteFileAtomic(file, WriteAchievementState(record_), &why)) log::Warn("実績の記録を書けません: {}", why);
        recordRead_ = false;
    }

    void DrawRecordBar(ui::Context& c, const Rect& r) {
        size_t got = 0;
        for (const Achievement& a : list_->achievements) got += IsUnlocked(record_, a.id) ? 1 : 0;
        Label(c, {r.x, r.y, kLabelW, r.h}, Tr(L"記録"), theme::TextDim, true);
        const std::wstring text = TrF(L"エディターの Play で取った物: {} / {}", got, list_->achievements.size());
        Label(c, {r.x + kLabelW, r.y, std::max(0.f, r.w - kLabelW - 160), r.h}, text, theme::Text);
        const std::wstring clear = Tr(L"全部取り消す");
        const float cw = w::ButtonWidth(c, clear);
        const bool any = !record_.unlocked.empty() || !record_.progress.empty();
        if (w::Button(c, "ach.clearall", {r.Right() - cw, r.y + 2, cw, r.h - 4}, clear, w::ButtonKind::Secondary, any)) {
            ClearAllAchievements(record_);
            WriteRecord();
        }
        if (c.IsHovered({r.Right() - cw, r.y, cw, r.h})) w::Tooltip(c, Tr(L"この PC のエディターの Play の記録 (Library/Saves/achievements.json) を消します。Undo できません。書き出したゲームの記録は変わりません"));
    }

    // --- 絵 -----------------------------------------------------------------------------------------

    // Assets の画像 (数秒に 1 回さがす)。
    void ScanImages() {
        const auto now = std::chrono::steady_clock::now();
        if (scanned_ != std::chrono::steady_clock::time_point{} && now - scanned_ < std::chrono::seconds(3)) return;
        scanned_ = now;
        images_.clear();
        std::error_code ec;
        std::vector<fs::path> found;
        for (fs::recursive_directory_iterator it(host_->GetProject().AssetsDir(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            if (it->is_regular_file(ec) && asset::KindOf(PathToUtf8(it->path().filename()), false) == asset::Kind::Image) found.push_back(it->path());
        }
        std::sort(found.begin(), found.end());
        for (const fs::path& f : found) {
            if (const AssetRef ref = host_->AssetOf(f); !ref.Empty()) images_.push_back(ref);
        }
    }

    struct Picture {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        uint32_t width = 0, height = 0;
        fs::file_time_type when{};
        bool tried = false;
    };

    const Picture* PictureOf(ui::Context& c, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        platform::Gfx& gfx = host_->Graphics();
        if (gfx.Generation() != generation_) {
            pictures_.clear();
            generation_ = gfx.Generation();
        }
        const fs::path file = host_->AssetFile(ref);
        std::error_code ec;
        const auto when = file.empty() ? fs::file_time_type{} : fs::last_write_time(file, ec);
        Picture& p = pictures_[ref.guid];
        if (p.tried && p.when == when) return p.bitmap ? &p : nullptr;
        p = {};
        p.tried = true;
        p.when = when;
        if (file.empty()) return nullptr;
        if (const auto size = platform::ImageFileSize(gfx.Wic(), file)) {
            p.width = size->first;
            p.height = size->second;
        }
        std::string why;
        if (const auto img = platform::LoadImageFile(gfx.Wic(), file, platform::PixelOrder::PremultipliedBgra, {128, 128}, &why)) {
            p.bitmap = platform::BitmapFromImage(c.P().DC(), *img);
        }
        return p.bitmap ? &p : nullptr;
    }

    std::wstring ImageName(const AssetRef& ref) const {
        if (ref.Empty()) return Tr(L"(なし)");
        const fs::path f = host_->AssetFile(ref);
        return f.empty() ? Tr(L"(見つかりません)") : f.filename().wstring();
    }

    // --- 実績の行 -----------------------------------------------------------------------------------

    static float BlockHeight(size_t problems) { return kRow * 3 + kRow * static_cast<float>(problems) + 6; }
    float ContentHeight(const std::vector<ListProblem>& problems) const {
        return kRow * static_cast<float>(list_->achievements.size()) * 3 + kRow * static_cast<float>(problems.size()) +
               6 * static_cast<float>(list_->achievements.size()) + kRow * 2;
    }

    void DrawAchievement(ui::Context& c, const Rect& view, float y, size_t i, const Achievement& a, const std::vector<std::wstring>& problems) {
        const std::string base = "ach." + std::to_string(i) + ".";
        const float h = BlockHeight(problems.size()) - 6;
        const Rect block{view.x, y, view.w, h};
        w::DrawRow(c, block, {.hovered = c.IsHovered(block), .flat = true});
        Label(c, {view.x + 4, y, kIndexW - 6, kRow}, std::to_wstring(i + 1), theme::TextFaint);
        const bool got = IsUnlocked(record_, a.id);
        // 絵: 取っていればその絵、まだならまだの絵 (無ければ取った絵を薄く)。
        const Rect pic{view.x + kIndexW, y + 4, kIconW - 8, kIconW - 8};
        const AssetRef shown = !got && !a.iconLocked.Empty() ? a.iconLocked : a.icon;
        if (const Picture* p = PictureOf(c, shown)) {
            w::DrawThumbnail(c, pic, p->bitmap.Get(), !got && a.iconLocked.Empty());
        } else {
            w::DrawIcon(c, pic, w::Icon::Image, theme::TextFaint);
        }
        const float left = view.x + kIndexW + kIconW;
        const float right = view.Right() - kToolsW - kGap;
        // 1 行目: ID・名前・目標・隠す。
        float x = left;
        Field(c, base + "id", {x, y + 3, 170, kRow - 6}, a.id, Tr(L"ID (英数字と _)"), i, [](Achievement& t, const std::string& v) { t.id = v; });
        x += 170 + kGap;
        const float goalW = 70, hiddenW = 80;
        const float nameW = std::max(60.f, right - x - goalW - hiddenW - kLabelW - 3 * kGap);
        TextsField(c, base + "name", {x, y + 3, nameW, kRow - 6}, a.name, i, &Achievement::name);
        x += nameW + kGap;
        Label(c, {x, y, kLabelW, kRow}, Tr(L"目標"), theme::TextDim);
        x += kLabelW;
        float goal = static_cast<float>(a.goal);
        if (w::NumberField(c, base + "goal", {x, y + 3, goalW, kRow - 6}, goal, 0, static_cast<float>(kGoalMax), numberText_[base + "goal"])) {
            const int g = static_cast<int>(goal);
            EditRow(i, TrU8("実績を変更"), Gesture(c, base + "goal"), [g](Achievement& t) { t.goal = g; });
        }
        if (c.IsHovered({x, y, goalW, kRow})) w::Tooltip(c, Tr(L"0: 取る / 取らないだけ。1 以上: 進み具合つき (この数に届くと取る)"));
        x += goalW + kGap;
        bool hidden = a.hidden;
        if (w::Checkbox(c, base + "hidden", {x, y + 3, hiddenW, kRow - 6}, hidden, Tr(L"隠す"))) {
            EditRow(i, TrU8("実績を変更"), 0, [hidden](Achievement& t) { t.hidden = hidden; });
        }
        // 道具: 上へ・下へ・消す。
        const float tx = view.Right() - kToolsW;
        if (w::IconButton(c, base + "up", {tx, y + 3, 24, kRow - 6}, w::Icon::ChevronUp, i > 0)) Move(i, -1);
        if (w::IconButton(c, base + "down", {tx + 26, y + 3, 24, kRow - 6}, w::Icon::ChevronDown, i + 1 < list_->achievements.size())) Move(i, 1);
        if (w::IconButton(c, base + "del", {tx + 52, y + 3, 24, kRow - 6}, w::Icon::Trash)) {
            Edit(TrU8("実績を消す"), 0, [i](AchievementList& l) {
                if (i >= l.achievements.size()) return false;
                l.achievements.erase(l.achievements.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            });
        }
        // 2 行目: 説明。
        y += kRow;
        Label(c, {left, y, kLabelW, kRow}, Tr(L"説明"), theme::TextDim);
        TextsField(c, base + "desc", {left + kLabelW, y + 3, std::max(60.f, right - left - kLabelW), kRow - 6}, a.description, i, &Achievement::description);
        // 3 行目: 絵 2 枚・記録。
        y += kRow;
        x = left;
        x = IconBox(c, base + "icon", x, y, Tr(L"絵 (取った)"), a.icon, i, MenuFor::Icon);
        x = IconBox(c, base + "iconl", x, y, Tr(L"絵 (まだ)"), a.iconLocked, i, MenuFor::IconLocked);
        // 記録: 取った (日時) / 進み具合。取り消す。
        const Rect rec{x, y, std::max(0.f, view.Right() - x - 4), kRow};
        std::wstring state;
        if (got) state = TrF(L"✓ 取った {}", When(record_.unlocked.at(a.id)));
        else if (a.goal > 0) state = TrF(L"進み具合 {} / {}", ProgressOf(record_, a), a.goal);
        else state = Tr(L"まだ");
        const std::wstring clear = Tr(L"取り消す");
        const float cw = w::ButtonWidth(c, clear);
        Label(c, {rec.x, rec.y, std::max(0.f, rec.w - cw - kGap), rec.h}, state, got ? theme::Accent : theme::TextDim);
        const bool has = got || record_.progress.count(a.id) > 0;
        if (w::Button(c, base + "clear", {rec.Right() - cw, rec.y + 3, cw, kRow - 6}, clear, w::ButtonKind::Secondary, has)) {
            ClearAchievement(record_, a.id);
            WriteRecord();
        }
        // 問題 (赤)。
        y += kRow;
        for (const std::wstring& p : problems) {
            w::DrawIcon(c, {left, y + 6, 18, kRow - 12}, w::Icon::Error, theme::Danger);
            Label(c, {left + 22, y, std::max(0.f, right - left - 22), kRow}, p, theme::Danger);
            y += kRow;
        }
    }

    // 絵の欄 (ラベル・選ぶ・Steam の大きさの注意)。次の x を返す。
    float IconBox(ui::Context& c, const std::string& id, float x, float y, const std::wstring& label, const AssetRef& ref, size_t i, MenuFor what) {
        const float lw = w::ButtonWidth(c, label);
        Label(c, {x, y, lw, kRow}, label, theme::TextDim);
        x += lw;
        if (w::ComboBox(c, id, {x, y + 3, 170, kRow - 6}, ImageName(ref)).clicked) Open(what, x, y + kRow, i);
        x += 170;
        if (const Picture* p = PictureOf(c, ref); p && (p->width != kSteamIconSize || p->height != kSteamIconSize) && p->width > 0) {
            const Rect mark{x + 2, y + 6, 18, kRow - 12};
            w::DrawIcon(c, mark, w::Icon::Warning, theme::Warn);
            if (c.IsHovered({x, y, 22, kRow})) w::Tooltip(c, TrF(L"Steam の実績の絵は {} x {} の正方形です (この絵は {} x {})", kSteamIconSize, kSteamIconSize, p->width, p->height));
        }
        return x + 22 + kGap;
    }

    // --- メニュー -----------------------------------------------------------------------------------

    void Open(MenuFor what, float x, float y, size_t row) {
        menuFor_ = what;
        menuRow_ = row;
        menu_.OpenAt(x, y);
    }

    void Menus(ui::Context& c) {
        if (!menu_.open || !list_) return;
        std::vector<w::MenuItem> items;
        auto add = [&](std::wstring label, bool checked) {
            w::MenuItem m;
            m.label = std::move(label);
            m.checked = checked;
            items.push_back(std::move(m));
        };
        const Achievement* row = menuRow_ < list_->achievements.size() ? &list_->achievements[menuRow_] : nullptr;
        switch (menuFor_) {
            case MenuFor::Language:
                for (size_t l = 0; l < langs_.size(); ++l) add(game_ui::LanguageLabel(langs_[l]), l == lang_);
                break;
            case MenuFor::Corner:
                for (int k = 0; k < 5; ++k) add(Tr(kCornerLabels[k]), static_cast<int>(list_->notice.corner) == k);
                break;
            case MenuFor::Icon:
            case MenuFor::IconLocked: {
                const AssetRef now = row ? (menuFor_ == MenuFor::Icon ? row->icon : row->iconLocked) : AssetRef{};
                add(Tr(L"(なし)"), now.Empty());
                for (const AssetRef& img : images_) add(ImageName(img), img == now);
                break;
            }
            case MenuFor::None: break;
        }
        const int picked = w::MenuPopup(c, menu_, items, 260.f);
        if (picked < 0) return;
        const size_t i = menuRow_;
        switch (menuFor_) {
            case MenuFor::Language: lang_ = static_cast<size_t>(picked); break;
            case MenuFor::Corner:
                Edit(TrU8("実績の知らせを変更"), 0, [picked](AchievementList& l) {
                    l.notice.corner = static_cast<NoticeCorner>(picked);
                    return true;
                });
                break;
            case MenuFor::Icon:
            case MenuFor::IconLocked: {
                const AssetRef chosen = picked == 0 || static_cast<size_t>(picked - 1) >= images_.size() ? AssetRef{} : images_[static_cast<size_t>(picked - 1)];
                const bool locked = menuFor_ == MenuFor::IconLocked;
                EditRow(i, TrU8("実績の絵を変える"), 0, [&](Achievement& a) { (locked ? a.iconLocked : a.icon) = chosen; });
                break;
            }
            case MenuFor::None: break;
        }
    }

    editor::SoftwareHost* host_ = nullptr;
    AssetRef ref_, loadedRef_;
    std::string bytes_;
    std::optional<AchievementList> list_;
    std::string loadError_;
    std::vector<std::string> langs_;
    size_t lang_ = 0;
    AchievementState record_;
    bool recordRead_ = false;
    fs::file_time_type recordTime_{};
    std::vector<AssetRef> images_;
    std::chrono::steady_clock::time_point scanned_{};
    std::map<std::string, Picture> pictures_;
    uint64_t generation_ = 0;
    w::Popup menu_;
    MenuFor menuFor_ = MenuFor::None;
    size_t menuRow_ = 0;
    std::map<std::string, std::string> numberText_;
    std::string secondsText_;
    ui::Id held_ = 0;
    uint64_t gesture_ = 0;
};

}  // namespace

std::unique_ptr<game_production::SceneView> CreateAchievementPanel() { return std::make_unique<AchievementPanel>(); }

}  // namespace rm::achievements
