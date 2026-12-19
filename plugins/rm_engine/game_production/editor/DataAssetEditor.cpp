#include "rm_engine/game_production/editor/DataAssetEditor.h"

#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "core/reflect/Object.h"
#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "editor/plugin/Software.h"
#include "rm_engine/game_production/runtime/DataAssets.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <map>
#include <memory>

namespace rm::game_production {

namespace {

using editor::Tr;
using editor::TrF;
using editor::TrKey;

struct Source {
    const ScriptModule* module = nullptr;
    uint64_t generation = 1;
};
Source& Src() {
    static Source s;
    return s;
}

// 選んでいる .rmdata の、今の中身から読んだ値 (インスペクターの欄が指す)。
struct Edit {
    std::string bytes;
    uint64_t generation = 0;
    std::string typeName;
    const reflect::TypeDesc* type = nullptr;
    reflect::Object object;
    reflect::Unknowns unknowns;
    bool parsed = false;
};
std::map<std::string, std::unique_ptr<Edit>>& Edits() {
    static std::map<std::string, std::unique_ptr<Edit>> edits;
    return edits;
}

const DataTypeInfo* TypeInfoOf(std::string_view name) {
    if (!Src().module) return nullptr;
    for (const DataTypeInfo& d : Src().module->DataTypes()) {
        if (d.name == name) return &d;
    }
    return nullptr;
}

std::vector<editor::InspectBlock> Blocks(const editor::AssetContentAccess& access) {
    std::vector<editor::InspectBlock> out;
    const std::optional<std::string> bytes = access.content();
    if (!bytes) return out;
    std::unique_ptr<Edit>& slot = Edits()[access.guid];
    if (!slot) slot = std::make_unique<Edit>();
    Edit& e = *slot;
    if (e.bytes != *bytes || e.generation != Src().generation) {
        e.bytes = *bytes;
        e.generation = Src().generation;
        e.object = reflect::Object();
        e.unknowns = {};
        e.type = nullptr;
        const std::optional<DataDoc> doc = ParseDataAsset(*bytes);
        e.parsed = doc.has_value();
        e.typeName = doc ? doc->type : std::string();
        if (const DataTypeInfo* info = doc ? TypeInfoOf(doc->type) : nullptr; info && info->type) {
            e.type = info->type;
            e.object = reflect::Object(*e.type);
            reflect::Load(*e.type, e.object.Get(), doc->data, &e.unknowns);
        }
    }
    if (!e.type || e.object.Empty()) {
        editor::InspectBlock note;
        note.note = !e.parsed ? Tr(L"このファイルはデータとして読めません (JSON が壊れているか、型がありません)")
                              : TrF(L"型「{}」がスクリプトにありません。スクリプトをビルドするか、その RM_STRUCT を戻してください (値はファイルに残っています)",
                                    Utf8ToWide(e.typeName));
        out.push_back(std::move(note));
        return out;
    }
    const DataTypeInfo* info = TypeInfoOf(e.typeName);
    editor::InspectBlock b;
    b.type = e.type;
    b.title = Utf8ToWide(info ? info->label : e.typeName);
    b.note = TrF(L"スクリプトの型 {} の値です。rm::DataRef<{}> の欄にドラッグするか、rm::Data::All で読みます。Ctrl+Z で戻せます",
                 Utf8ToWide(e.typeName), Utf8ToWide(e.typeName));
    const std::string guid = access.guid;
    b.resolve = [guid]() -> reflect::EditTarget {
        const auto it = Edits().find(guid);
        if (it == Edits().end() || !it->second->type || it->second->object.Empty()) return {};
        return {it->second->object.Get(), &it->second->unknowns};
    };
    b.onEdit = [access](editor::InspectBlock::Change ch) {
        // 今の中身に、この欄だけを変えたもの (ほかの欄・知らないキーはそのまま)。
        const std::optional<std::string> now = access.content();
        if (!now) return;
        const std::optional<DataDoc> doc = ParseDataAsset(*now);
        const DataTypeInfo* info = doc ? TypeInfoOf(doc->type) : nullptr;
        if (!info || !info->type) return;
        reflect::Object o(*info->type);
        reflect::Unknowns u;
        reflect::Load(*info->type, o.Get(), doc->data, &u);
        const reflect::PathTarget pt = reflect::Resolve(*info->type, o.Get(), &u, ch.path);
        if (!pt.field) return;
        reflect::LoadField(*pt.field, pt.owner, ch.after, pt.unknowns, nullptr);
        const std::optional<json::Value> whole = json::Parse(*now);
        std::string after = WriteDataAsset(doc->type, reflect::Save(*info->type, o.Get(), &u), whole ? &*whole : nullptr);
        if (after != *now) access.set(std::move(after), std::move(ch.label), ch.merge);
    };
    out.push_back(std::move(b));
    return out;
}

std::function<std::vector<editor::InspectBlock>()> Open(const editor::AssetContentAccess& access) {
    return [access] { return Blocks(access); };
}

std::vector<editor::AssetCreateChoice> Choices() {
    std::vector<editor::AssetCreateChoice> out;
    if (!Src().module) return out;
    for (const DataTypeInfo& d : Src().module->DataTypes()) {
        const size_t cut = d.name.rfind("::");
        const std::string shortName = cut == std::string::npos ? d.name : d.name.substr(cut + 2);
        std::wstring label = Utf8ToWide(d.label);
        if (d.label != d.name) label += L" (" + Utf8ToWide(d.name) + L")";
        out.push_back({std::move(label), Utf8ToWide(shortName), FreshDataAsset(d)});
    }
    return out;
}

}  // namespace

void SetDataTypeSource(const ScriptModule* module) {
    Src().module = module;
    ++Src().generation;
}

void ForgetDataEdits() { Edits().clear(); }

void RegisterDataAssetEditor(editor::PluginRegistry& registry) {
    static const editor::AssetFileType kFile{
        .extension = kDataAssetExtension,
        .kind = kDataAssetKind,
        .type = &reflect::TypeOf<DataAssetFile>,
        .label = TrKey(L"データ"),
        .newName = TrKey(L"新しいデータ"),
        .folder = "Data",
        .open = &Open,
        .choices = &Choices,
    };
    registry.Contribute(editor::kAssetFileTypePoint, kFile);
}

}  // namespace rm::game_production
