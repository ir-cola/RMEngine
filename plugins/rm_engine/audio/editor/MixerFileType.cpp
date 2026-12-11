#include "rm_engine/audio/editor/MixerFileType.h"

#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "rm_engine/audio/runtime/Mixer.h"

namespace rm::audio {

namespace {

std::string Fresh() { return NewMixerFileBytes(); }

}  // namespace

std::string NewMixerFileBytes() {
    Mixer m = DefaultMixer();
    for (MixerBus& b : m.buses) {
        if (b.id == kMasterBusId) b.name = editor::TrU8("全体");
        if (b.id == kEffectsBusId) b.name = editor::TrU8("効果音");
    }
    return WriteMixer(m);
}

void RegisterMixerFileType(editor::PluginRegistry& registry) {
    using editor::TrKey;
    static const editor::AssetFileType kMixerFile{
        .extension = ".rmmixer",
        .kind = kMixerKind,
        .type = &reflect::TypeOf<MixerFile>,
        .label = TrKey(L"ミキサー"),
        .newName = TrKey(L"新しいミキサー"),
        .folder = "Audio",
        .note = TrKey(L"バスと効果は、ゲーム制作のパネル「ミキサー」で変えます (ゲームの設定の「ミキサー」に選んだファイル)"),
        .fresh = &Fresh,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kMixerFile);
}

}  // namespace rm::audio
