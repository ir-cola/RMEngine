#include "OptionControl.h"

#include "RMOptions.h"
#include "RMUI.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

// "a, b,c" → {"a", "b", "c"}
std::vector<std::string> Split(const std::string& list) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
        while (!cur.empty() && cur.back() == ' ') cur.pop_back();
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
    };
    for (char c : list) {
        if (c == ',') flush();
        else cur += c;
    }
    flush();
    return out;
}

std::string Join(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) out += (out.empty() ? "" : ", ") + n;
    return out;
}

int IndexOf(const std::vector<std::string>& list, const std::string& name) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] == name) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace

void OptionControl::BeginPlay(rm::Entity self) { Show(self); }

void OptionControl::OnEvent(rm::Entity self, const rm::Event& e) {
    if (e.Is("OptionsChanged")) {
        Show(self);
        return;
    }
    if (!e.Is(rm::UI::kChanged)) return;
    const float v = rm::UI::Value(self);
    switch (kind) {
    case OptionKind::Number: rm::Options::SetNumber(group, field, v); break;
    case OptionKind::Toggle: rm::Options::SetBool(group, field, v != 0); break;
    case OptionKind::Choice: {
        const std::vector<std::string> list = Split(choices);
        const int i = static_cast<int>(v + 0.5f);
        if (i >= 0 && i < static_cast<int>(list.size())) rm::Options::SetText(group, field, list[static_cast<size_t>(i)]);
        break;
    }
    case OptionKind::ListItem: {
        std::vector<std::string> names = Split(rm::Options::Text(group, field));
        const int at = IndexOf(names, item);
        if (v != 0 && at < 0) names.push_back(item);
        if (v == 0 && at >= 0) names.erase(names.begin() + at);
        rm::Options::SetText(group, field, Join(names));
        break;
    }
    }
    Show(self);
}

void OptionControl::Show(rm::Entity self) {
    std::string value;
    switch (kind) {
    case OptionKind::Number: {
        const double n = rm::Options::Number(group, field, rm::UI::Value(self));
        rm::UI::SetValue(self, static_cast<float>(n));
        char buf[32];
        std::snprintf(buf, sizeof(buf), n == static_cast<int>(n) ? "%.0f" : "%.1f", n);
        value = buf + unit;
        break;
    }
    case OptionKind::Toggle: rm::UI::SetOn(self, rm::Options::Bool(group, field, rm::UI::IsOn(self))); break;
    case OptionKind::Choice: {
        const std::vector<std::string> list = Split(choices), names = Split(choiceNames);
        const int i = IndexOf(list, rm::Options::Text(group, field));
        if (i >= 0) rm::UI::SetValue(self, static_cast<float>(i));
        if (i >= 0) value = i < static_cast<int>(names.size()) ? names[static_cast<size_t>(i)] : list[static_cast<size_t>(i)];
        break;
    }
    case OptionKind::ListItem: rm::UI::SetOn(self, IndexOf(Split(rm::Options::Text(group, field)), item) >= 0); break;
    }
    if (const rm::Entity l(label); l.Valid()) rm::UI::SetText(l, value.empty() ? title : title + "  " + value);
}
