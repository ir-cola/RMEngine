#include "LanguageButton.h"

#include "RMLang.h"

#include <string>
#include <vector>

void LanguageButton::BeginPlay(rm::Entity self) {
    (void)self;
    rm::Log::Info("会話の見本: 今の言語は " + rm::Lang::Current());
}

void LanguageButton::OnClick(rm::Entity self) {
    (void)self;
    const std::vector<std::string> list = rm::Lang::List();
    if (list.empty()) return;
    size_t i = 0;
    while (i < list.size() && list[i] != rm::Lang::Current()) ++i;
    const std::string next = list[(i + 1) % list.size()];
    if (rm::Lang::Set(next)) rm::Log::Info("会話の見本: 言語を " + next + " にしました");
}
