// かなを漢字の候補に: Windows の Windows.Data.Text.TextConversionGenerator (Windows 8.1 から。日本語の
// 入力 (IME) の辞書を使う: ゲームに辞書を入れない)。候補は非同期に来る (UI のスレッドで待てない: C++/WinRT は
// STA で .get() を止める) ので、聞いた読みを覚え、来た物をロックの後ろに置く。呼ぶ側は毎フレーム聞き直す。
// プログラムの終わりまで持つ (壊さない: Windows の部品より後に手放すと落ちることがあるため。PadsWgi と同じ)。

#include "rm_engine/game_ui/runtime/KanaConvert.h"

#include <winrt/Windows.Data.Text.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <mutex>
#include <unordered_map>
#include <unordered_set>

// C++/WinRT が呼ぶ Windows の関数 (RoGetActivationFactory ...)。書き出したゲームのリンクにも運ぶ。
#pragma comment(lib, "windowsapp.lib")

namespace rm::game_ui {

namespace {

namespace wdt = winrt::Windows::Data::Text;

struct Converter {
    std::mutex lock;
    bool tried = false, ok = false;
    wdt::TextConversionGenerator generator{nullptr};
    std::unordered_map<std::wstring, std::vector<std::wstring>> done;
    std::unordered_set<std::wstring> asking;
};

Converter& State() {
    static Converter* c = new Converter;  // (壊さない: 上のとおり)
    return *c;
}

}  // namespace

std::optional<std::vector<std::wstring>> KanaCandidates(const std::wstring& reading) {
    if (reading.empty()) return std::vector<std::wstring>();
    Converter& c = State();
    wdt::TextConversionGenerator generator{nullptr};
    {
        std::lock_guard<std::mutex> g(c.lock);
        if (const auto it = c.done.find(reading); it != c.done.end()) return it->second;
        if (c.asking.contains(reading)) return std::nullopt;
        if (!c.tried) {
            c.tried = true;
            try {
                c.generator = wdt::TextConversionGenerator(L"ja");
                c.ok = !c.generator.LanguageAvailableButNotInstalled();
            } catch (...) {
                c.ok = false;
            }
        }
        if (!c.ok) return std::vector<std::wstring>();  // (日本語の入力が無い: かなのまま)
        if (c.done.size() > 512) c.done.clear();
        c.asking.insert(reading);
        generator = c.generator;
    }
    auto finish = [reading](std::vector<std::wstring> out) {
        Converter& s = State();
        std::lock_guard<std::mutex> g(s.lock);
        s.asking.erase(reading);
        s.done[reading] = std::move(out);
    };
    try {
        auto op = generator.GetCandidatesAsync(winrt::hstring(reading), 30);
        op.Completed([finish](const auto& done, winrt::Windows::Foundation::AsyncStatus status) {
            std::vector<std::wstring> out;
            try {
                if (status == winrt::Windows::Foundation::AsyncStatus::Completed) {
                    for (const winrt::hstring& h : done.GetResults()) out.emplace_back(h.c_str());
                }
            } catch (...) {
            }
            finish(std::move(out));
        });
    } catch (...) {
        finish({});
    }
    return std::nullopt;
}

}  // namespace rm::game_ui
