#include "rm_engine/debug_console/runtime/Console.h"

#include <algorithm>
#include <format>

namespace rm::debug_console {

namespace {

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool SameAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (Lower(a[i]) != Lower(b[i])) return false;
    }
    return true;
}

bool StartsAscii(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && SameAscii(text.substr(0, prefix.size()), prefix);
}

bool ContainsAscii(std::string_view text, std::string_view part) {
    if (part.empty()) return true;
    for (size_t i = 0; i + part.size() <= text.size(); ++i) {
        if (SameAscii(text.substr(i, part.size()), part)) return true;
    }
    return false;
}

bool IsSpace(char c) { return c == ' ' || c == '\t'; }

}  // namespace

std::vector<std::string> SplitArgs(std::string_view line) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && IsSpace(line[i])) ++i;
        if (i >= line.size()) break;
        std::string word;
        if (line[i] == '"') {
            ++i;
            while (i < line.size() && line[i] != '"') {
                if (line[i] == '\\' && i + 1 < line.size() && (line[i + 1] == '"' || line[i + 1] == '\\')) ++i;
                word += line[i++];
            }
            if (i < line.size()) ++i;  // (閉じる ")
        } else {
            while (i < line.size() && !IsSpace(line[i])) word += line[i++];
        }
        out.push_back(std::move(word));
    }
    return out;
}

bool IsCommandName(std::string_view name) {
    if (name.empty() || name.size() > 64) return false;
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (!letter(name[0])) return false;
    return std::all_of(name.begin(), name.end(),
                       [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'; });
}

std::optional<bool> ParseOnOff(std::string_view word) {
    for (std::string_view w : {"on", "オン", "1", "true"}) {
        if (SameAscii(word, w)) return true;
    }
    for (std::string_view w : {"off", "オフ", "0", "false"}) {
        if (SameAscii(word, w)) return false;
    }
    return std::nullopt;
}

std::string JoinArgs(std::span<const std::string> args) {
    std::string out;
    for (const std::string& a : args) {
        if (!out.empty()) out += ' ';
        out += a;
    }
    return out;
}

void Console::Print(LineKind kind, std::string_view text) {
    size_t start = 0;
    while (true) {
        const size_t end = text.find('\n', start);
        std::string_view part = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        std::string line;
        line.reserve(part.size());
        for (char c : part) {
            if (c != '\r') line += c;
        }
        lines_.push_back({kind, std::move(line), clock_});
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    while (lines_.size() > kMaxLines) lines_.pop_front();
}

bool Console::Add(Command command, std::string* why) {
    if (!IsCommandName(command.name)) {
        if (why) *why = std::format("コマンドの名前「{}」は使えません (英字で始まる英字・数字・. _ -、64 文字まで)", command.name);
        return false;
    }
    if (command.alias.find_first_of(" \t\r\n\"") != std::string::npos) {
        if (why) *why = std::format("別名「{}」に空白や \" は使えません", command.alias);
        return false;
    }
    for (std::string_view word : {std::string_view(command.name), std::string_view(command.alias)}) {
        if (word.empty()) continue;
        if (const Command* old = Find(word)) {
            if (why) *why = std::format("「{}」はもうあります (コマンド {})", word, old->name);
            return false;
        }
    }
    if (!command.run) {
        if (why) *why = std::format("コマンド {} に中身がありません", command.name);
        return false;
    }
    commands_.push_back(std::move(command));
    return true;
}

bool Console::Remove(std::string_view word) {
    const auto it = std::find_if(commands_.begin(), commands_.end(),
                                 [&](const Command& c) { return SameAscii(c.name, word) || (!c.alias.empty() && c.alias == word); });
    if (it == commands_.end()) return false;
    commands_.erase(it);
    return true;
}

size_t Console::RemoveOwnedBy(const void* owner) {
    return std::erase_if(commands_, [&](const Command& c) { return c.owner && (!owner || c.owner == owner); });
}

const Command* Console::Find(std::string_view word) const {
    if (word.empty()) return nullptr;
    for (const Command& c : commands_) {
        if (SameAscii(c.name, word) || (!c.alias.empty() && c.alias == word)) return &c;
    }
    return nullptr;
}

bool Console::Submit(std::string_view line) {
    const std::vector<std::string> words = SplitArgs(line);
    browsing_ = false;
    historyAt_ = history_.size();
    draft_.clear();
    if (words.empty()) return false;
    const std::string text(line);
    if (history_.empty() || history_.back() != text) {
        history_.push_back(text);
        if (history_.size() > kMaxHistory) history_.erase(history_.begin());
    }
    historyAt_ = history_.size();
    return Run(line, true);
}

bool Console::Run(std::string_view line, bool echo) {
    const std::vector<std::string> words = SplitArgs(line);
    if (words.empty()) return false;
    if (echo) Print(LineKind::Input, std::format("> {}", line));
    const Command* c = Find(words[0]);
    if (!c) {
        Fail(std::format("「{}」というコマンドはありません (help で一覧)", words[0]));
        return false;
    }
    // (中身がコマンドを足す・外す (自分も) ことがある: 呼ぶ前に写す)
    const CommandFn run = c->run;
    run(*this, std::span<const std::string>(words).subspan(1));
    return true;
}

std::optional<std::string> Console::HistoryBack(std::string_view current) {
    if (history_.empty()) return std::nullopt;
    if (!browsing_) {
        browsing_ = true;
        draft_ = std::string(current);
        historyAt_ = history_.size();
    }
    if (historyAt_ == 0) return std::nullopt;
    --historyAt_;
    return history_[historyAt_];
}

std::optional<std::string> Console::HistoryForward() {
    if (!browsing_) return std::nullopt;
    if (historyAt_ + 1 >= history_.size()) {
        browsing_ = false;
        historyAt_ = history_.size();
        return draft_;
    }
    ++historyAt_;
    return history_[historyAt_];
}

std::string Console::Complete(std::string_view text) {
    size_t lead = 0;
    while (lead < text.size() && IsSpace(text[lead])) ++lead;
    const std::string_view word = text.substr(lead);
    if (word.empty() || word.find_first_of(" \t") != std::string_view::npos) return std::string(text);
    std::vector<std::string> found;
    for (const Command& c : commands_) {
        if (StartsAscii(c.name, word)) found.push_back(c.name);
        if (!c.alias.empty() && c.alias.starts_with(word)) found.push_back(c.alias);
    }
    if (found.empty()) return std::string(text);
    if (found.size() == 1) return found[0] + " ";
    std::sort(found.begin(), found.end());
    // 共通の所 (英字は大文字小文字を同じに見る。UTF-8 の途中で切らない)
    size_t common = found[0].size();
    for (const std::string& f : found) {
        size_t n = 0;
        while (n < common && n < f.size() && Lower(f[n]) == Lower(found[0][n])) ++n;
        common = n;
    }
    while (common > 0 && common < found[0].size() && (static_cast<unsigned char>(found[0][common]) & 0xC0) == 0x80) --common;
    std::string list;
    for (const std::string& f : found) {
        if (!list.empty()) list += "  ";
        list += f;
    }
    Reply(list);
    return common > word.size() ? found[0].substr(0, common) : std::string(text);
}

void Console::SetFilter(LogFilter level, std::string text) {
    filter_ = level;
    filterText_ = std::move(text);
}

bool Console::Shown(const ConsoleLine& line) const {
    switch (line.kind) {
    case LineKind::Input:
    case LineKind::Reply:
    case LineKind::Fail:
        return true;
    case LineKind::Info:
        if (filter_ != LogFilter::All) return false;
        break;
    case LineKind::Warn:
        if (filter_ == LogFilter::Error) return false;
        break;
    case LineKind::Error:
        break;
    }
    return ContainsAscii(line.text, filterText_);
}

}  // namespace rm::debug_console
