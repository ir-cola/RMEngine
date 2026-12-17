#include "ConsoleSample.h"

void ConsoleSample::BeginPlay(rm::Entity self) {
    (void)self;
    count = 0;
    const bool added = rm::Console::Add("hello", "あいさつ", "あいさつを返す。hello 名前: その人に", [this](const rm::Console::Args& args) {
        ++count;
        const std::string who = args.empty() ? "みなさん" : args[0];
        rm::Console::Print(greeting + "、" + who + "!");
        rm::Log::Info("コンソールの見本: hello を " + std::to_string(count) + " 回動かしました (" + who + ")");
    });
    rm::Log::Info(added ? "コンソールの見本: コマンド hello を足しました" : "コンソールの見本: コマンド hello を足せませんでした");
    // 打ったのと同じように動かす (コンソールを開かなくても動く)。
    rm::Console::Run("あいさつ テスト");
}
