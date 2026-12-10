// スクリプトの API (RMDialog.h / RMDialogAbi.h): 会話を始める・終える・進める。会話のサービス (DialogService) を通す。

#include "rm_engine/game_dialog/runtime/ScriptDialog.h"

#include "rm_engine/game_dialog/runtime/DialogService.h"
#include "rm_engine/game_dialog/runtime/sdk/RMDialogAbi.h"

#include <format>
#include <limits>

namespace rm::game_dialog {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

DialogService* Service(void* ctx) {
    ScriptWorld& w = World(ctx);
    return w.services ? dynamic_cast<DialogService*>(w.services->Find(kDialogServiceName)) : nullptr;
}

int ToEntity(uint64_t id) { return id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(id) : 0; }

int Start(void* ctx, const char* guid, uint64_t partner, uint64_t canvas) {
    DialogService* d = Service(ctx);
    ScriptWorld& w = World(ctx);
    if (!d) {
        w.TellOnce("dialog:none", "rm::Dialog::Start: 会話のプラグインが動いていません");
        return 0;
    }
    AssetRef ref;
    ref.guid = guid ? guid : "";
    std::string why;
    if (d->Start(w, ref, ToEntity(partner), ToEntity(canvas), &why)) return 1;
    w.TellOnce("dialog:" + ref.guid + why, std::format("rm::Dialog::Start: {}", why));
    return 0;
}

int Running(void* ctx) {
    const DialogService* d = Service(ctx);
    return d && d->Running() ? 1 : 0;
}

void Stop(void* ctx) {
    if (DialogService* d = Service(ctx)) d->Stop(World(ctx));
}

void Next(void* ctx) {
    if (DialogService* d = Service(ctx)) d->Next();
}

int LastChoice(void* ctx) {
    const DialogService* d = Service(ctx);
    return d ? d->LastChoice() : -1;
}

int Choose(void* ctx, int option) {
    DialogService* d = Service(ctx);
    return d && d->Choose(World(ctx), option) ? 1 : 0;
}

constexpr RmDialogApi kTable{&Start, &Running, &Stop, &Next, &LastChoice, &Choose};

}  // namespace

const game_production::ScriptApiPart& ScriptDialogPart() {
    static const game_production::ScriptApiPart part{RM_PART_DIALOG, RM_PART_DIALOG_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_dialog
