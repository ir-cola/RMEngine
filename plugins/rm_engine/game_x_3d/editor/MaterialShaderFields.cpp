#include "rm_engine/game_x_3d/editor/MaterialShaderFields.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/reflect/Data.h"
#include "editor/app/Worker.h"
#include "editor/lang/Lang.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/space3d/runtime/MaterialShader.h"

#include <array>
#include <deque>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <typeinfo>
#include <utility>

namespace rm::game_x_3d {

namespace {

using editor::Tr;
namespace fs = std::filesystem;

// インスペクターが編集する物: 欄ごとに、どの型の欄にもなれる置き場 (欄 k は、その型の配列の k 番を使う)。
// 型の表の欄の「場所を返す関数」は関数ポインタなので、決まった数の置き場を前もって作っておく。
constexpr size_t kSlots = space3d::kMaterialShaderValues + space3d::kMaterialShaderTextures;
struct ShaderFieldSlots {
    std::array<float, kSlots> f{};
    std::array<Vec2, kSlots> v2{};
    std::array<Vec3, kSlots> v3{};
    std::array<Color, kSlots> c{};
    std::array<int, kSlots> i{};
    std::array<bool, kSlots> b{};
    std::array<AssetRef, kSlots> a{};
};

template <size_t K> void* SlotF(void* o) { return &static_cast<ShaderFieldSlots*>(o)->f[K]; }
template <size_t K> void* SlotV2(void* o) { return &static_cast<ShaderFieldSlots*>(o)->v2[K]; }
template <size_t K> void* SlotV3(void* o) { return &static_cast<ShaderFieldSlots*>(o)->v3[K]; }
template <size_t K> void* SlotC(void* o) { return &static_cast<ShaderFieldSlots*>(o)->c[K]; }
template <size_t K> void* SlotI(void* o) { return &static_cast<ShaderFieldSlots*>(o)->i[K]; }
template <size_t K> void* SlotB(void* o) { return &static_cast<ShaderFieldSlots*>(o)->b[K]; }
template <size_t K> void* SlotA(void* o) { return &static_cast<ShaderFieldSlots*>(o)->a[K]; }

using Access = void* (*)(void*);
template <size_t... K>
constexpr std::array<std::array<Access, kSlots>, 7> MakeAccess(std::index_sequence<K...>) {
    return {{{&SlotF<K>...}, {&SlotV2<K>...}, {&SlotV3<K>...}, {&SlotC<K>...}, {&SlotI<K>...}, {&SlotB<K>...}, {&SlotA<K>...}}};
}
constexpr auto kAccess = MakeAccess(std::make_index_sequence<kSlots>{});
enum Store : size_t { kF, kV2, kV3, kC, kI, kB, kA };

void ConstructSlots(void* p) { new (p) ShaderFieldSlots(); }
void DestructSlots(void* p) { static_cast<ShaderFieldSlots*>(p)->~ShaderFieldSlots(); }
void CopySlots(void* dst, const void* src) { *static_cast<ShaderFieldSlots*>(dst) = *static_cast<const ShaderFieldSlots*>(src); }
const std::type_info& SlotsType() { return typeid(ShaderFieldSlots); }

// 欄の型 -> 置き場と reflect の型。
std::pair<Store, reflect::FieldType> StoreOf(shader::ParamType t) {
    using shader::ParamType;
    switch (t) {
        case ParamType::Float: return {kF, reflect::FieldType::Float};
        case ParamType::Float2: return {kV2, reflect::FieldType::Vec2};
        case ParamType::Float3: return {kV3, reflect::FieldType::Vec3};
        case ParamType::Float4:
        case ParamType::Color: return {kC, reflect::FieldType::Color};
        case ParamType::Int: return {kI, reflect::FieldType::Int};
        case ParamType::Bool: return {kB, reflect::FieldType::Bool};
        case ParamType::Texture:
        case ParamType::DataTexture: return {kA, reflect::FieldType::AssetRef};
    }
    return {kF, reflect::FieldType::Float};
}

// シェーダーから作った型の表 (欄が変わるたびに作り直す。前のものはインスペクターがまだ指しているかもしれないので残す)。
struct FieldTable {
    std::deque<std::string> texts;  // 欄の名前・説明 (FieldDesc が指す: deque なので動かない)
    std::vector<reflect::FieldDesc> fields;
    std::vector<size_t> param;      // 欄 -> source.params の番号
    reflect::TypeDesc desc{};
};

std::unique_ptr<FieldTable> MakeTable(const space3d::MaterialShaderSource& source) {
    auto t = std::make_unique<FieldTable>();
    size_t slot = 0;
    for (size_t k = 0; k < source.params.size() && slot < kSlots; ++k) {
        const shader::Param& p = source.params[k];
        const auto [store, type] = StoreOf(p.type);
        reflect::FieldDesc f{};
        f.name = t->texts.emplace_back(p.name).c_str();
        f.value.type = type;
        f.access = kAccess[store][slot];
        f.edit = true;
        f.label = t->texts.emplace_back(p.label.empty() ? p.name : p.label).c_str();
        f.tooltip = t->texts.emplace_back(std::format("param {} ({})", p.name, std::string(shader::HlslType(p.type)))).c_str();
        if (p.hasRange) {
            f.hasMin = f.hasMax = true;
            f.min = p.min;
            f.max = p.max;
        }
        if (type == reflect::FieldType::Float || type == reflect::FieldType::Vec2 || type == reflect::FieldType::Vec3) {
            f.hasStep = true;
            f.step = 0.01;
        }
        if (type == reflect::FieldType::AssetRef) f.assetKinds = "image";
        f.line = p.line;
        t->fields.push_back(f);
        t->param.push_back(k);
        ++slot;
    }
    t->desc = reflect::TypeDesc{"rm::game_x_3d::MaterialShaderFields", "シェーダーの欄", reflect::TypeKind::Struct, sizeof(ShaderFieldSlots),
                                std::span<const reflect::FieldDesc>(t->fields), &ConstructSlots, &DestructSlots, &CopySlots, &SlotsType,
                                "MaterialShaderFields.cpp"};
    return t;
}

// 欄の値 (4 つの数: マテリアルの値か、シェーダーの初期値) <-> 置き場。
void ToSlot(ShaderFieldSlots& s, Store store, size_t slot, const std::array<float, 4>& v) {
    switch (store) {
        case kF: s.f[slot] = v[0]; break;
        case kV2: s.v2[slot] = {v[0], v[1]}; break;
        case kV3: s.v3[slot] = {v[0], v[1], v[2]}; break;
        case kC: s.c[slot] = {v[0], v[1], v[2], v[3]}; break;
        case kI: s.i[slot] = static_cast<int>(v[0]); break;
        case kB: s.b[slot] = v[0] != 0; break;
        case kA: break;
    }
}
std::array<float, 4> FromSlot(const ShaderFieldSlots& s, Store store, size_t slot) {
    switch (store) {
        case kF: return {s.f[slot], 0, 0, 0};
        case kV2: return {s.v2[slot].x, s.v2[slot].y, 0, 0};
        case kV3: return {s.v3[slot].x, s.v3[slot].y, s.v3[slot].z, 0};
        case kC: return {s.c[slot].r, s.c[slot].g, s.c[slot].b, s.c[slot].a};
        case kI: return {static_cast<float>(s.i[slot]), 0, 0, 0};
        case kB: return {s.b[slot] ? 1.f : 0.f, 0, 0, 0};
        case kA: break;
    }
    return {};
}

struct View {
    editor::AssetContentAccess access;
    // 今のシェーダー (0.25 秒ごとに読み直す)
    std::string shaderGuid;
    std::optional<std::string> code;
    double readAt = -1e9;
    std::optional<std::string> parsedCode;
    space3d::MaterialShaderSource source;
    std::vector<std::unique_ptr<FieldTable>> tables;  // 最後のものが今の表
    ShaderFieldSlots slots;
    reflect::Unknowns unknowns;  // (使わない: インスペクターが求める)
};

// マテリアルの今の中身を読み、`change` で変えて、Undo の 1 件として書く。
void EditMaterial(const View& v, std::string label, uint64_t merge, const std::function<void(Material&)>& change) {
    const auto bytes = v.access.content ? v.access.content() : std::nullopt;
    if (!bytes || !v.access.set) return;
    reflect::Unknowns u;
    std::string err;
    auto m = ReadMaterial(*bytes, &err, &u);
    if (!m) return;
    change(*m);
    v.access.set(WriteMaterial(*m, &u), std::move(label), merge);
}

// Assets/Shaders に見本のシェーダーを書き、このマテリアルの「シェーダー」に入れ、テキストエディターで開く。
void CreateShader(const View& v) {
    if (!v.access.assetsDir || !v.access.assetOf) return;
    const fs::path dir = v.access.assetsDir() / L"Shaders";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path file;
    for (int n = 1; n < 1000; ++n) {
        file = dir / (n == 1 ? std::wstring(L"NewShader.rmshader") : std::format(L"NewShader {}.rmshader", n));
        if (!fs::exists(file, ec)) break;
    }
    std::string err;
    if (!platform::WriteFileAtomic(file, space3d::NewMaterialShaderCode(), &err)) {
        log::Error("マテリアルのシェーダーを作れません ({}): {}", PathToUtf8(file.wstring()), err);
        return;
    }
    const AssetRef ref = v.access.assetOf(file);
    if (ref.Empty()) {
        log::Warn("マテリアルのシェーダーを作りましたが、アセットとして読めません: {}", PathToUtf8(file.wstring()));
        return;
    }
    EditMaterial(v, "新しいシェーダーを作る", 0, [&](Material& m) { m.shader = ref; });
    log::Info("マテリアルのシェーダーを作りました: {}", PathToUtf8(file.wstring()));
    editor::PostToUi([file] {
        if (!platform::OpenFileOutside(file)) log::Error("ファイルを開けませんでした: {}", PathToUtf8(file.wstring()));
    });
}

std::vector<editor::InspectBlock> Blocks(const std::shared_ptr<View>& view) {
    View& v = *view;
    const auto bytes = v.access.content ? v.access.content() : std::nullopt;
    std::string err;
    const auto mat = bytes ? ReadMaterial(*bytes, &err) : std::nullopt;
    if (!mat) return {};
    editor::InspectBlock block;
    block.title = Tr(L"シェーダーの欄");
    std::weak_ptr<View> weak = view;
    editor::w::Action make;
    make.label = Tr(L"新しいシェーダーを作る");
    make.run = [weak] {
        if (auto v = weak.lock()) CreateShader(*v);
    };
    block.menu.push_back(make);
    if (mat->shader.Empty()) {
        block.note = Tr(L"「シェーダー」に .rmshader を入れると、その面の塗り方で描き、シェーダーが宣言した欄 (色・数・絵) がここに出ます。⋮ の「新しいシェーダーを作る」で見本から始められます");
        v.shaderGuid.clear();
        return {std::move(block)};
    }
    // シェーダーのファイル (テキストエディターで保存した編集が出る: 0.25 秒ごとに読み直す)。
    const fs::path file = v.access.assetFile ? v.access.assetFile(mat->shader) : fs::path();
    const double now = platform::NowSeconds();
    if (mat->shader.guid != v.shaderGuid || now - v.readAt >= 0.25) {
        v.shaderGuid = mat->shader.guid;
        v.readAt = now;
        v.code = file.empty() ? std::nullopt : platform::ReadFileBytes(file, nullptr);
    }
    editor::w::Action open;
    open.label = Tr(L"シェーダーを開く");
    open.enabled = !file.empty();
    open.run = [file] {
        editor::PostToUi([file] {
            if (!platform::OpenFileOutside(file)) log::Error("ファイルを開けませんでした: {}", PathToUtf8(file.wstring()));
        });
    };
    block.menu.push_back(open);
    if (!v.code) {
        block.note = Tr(L"シェーダーのファイルが見つかりません。エンジンの塗りで描きます");
        return {std::move(block)};
    }
    if (v.code != v.parsedCode || v.tables.empty()) {
        v.parsedCode = v.code;
        v.source = space3d::ParseMaterialShader(*v.code);
        v.tables.push_back(MakeTable(v.source));
    }
    const FieldTable& table = *v.tables.back();
    // 置き場に今の値 (マテリアルの値。無ければシェーダーの初期値)。
    for (size_t k = 0; k < table.fields.size(); ++k) {
        const shader::Param& p = v.source.params[table.param[k]];
        const Store store = StoreOf(p.type).first;
        const MaterialShaderValue* given = ShaderValueOf(*mat, p.name);
        if (store == kA) {
            v.slots.a[k] = given ? given->image : AssetRef{};
        } else {
            ToSlot(v.slots, store, k, given ? std::array<float, 4>{given->value.r, given->value.g, given->value.b, given->value.a} : p.value);
        }
    }
    std::wstring note;
    if (!v.source.problems.empty()) {
        note = Tr(L"シェーダーに間違いがあるので、エンジンの塗りで描きます (くわしくはコンソール)");
    } else if (table.fields.empty()) {
        note = Tr(L"このシェーダーは欄を宣言していません (param 行で足せます)");
    } else {
        note = Tr(L"シェーダーが宣言した欄です。変えるとすぐシーンビューに出ます。Ctrl+Z で戻せます");
    }
    if (v.source.unlit) note += L"\n" + Tr(L"光を当てない (unlit)");
    block.note = std::move(note);
    if (table.fields.empty()) return {std::move(block)};
    block.type = &table.desc;
    block.resolve = [weak]() -> reflect::EditTarget {
        auto v = weak.lock();
        if (!v) return {};
        return {&v->slots, &v->unknowns};
    };
    const FieldTable* tp = &table;
    block.onEdit = [weak, tp](editor::InspectBlock::Change ch) {
        auto v = weak.lock();
        if (!v || v->tables.empty() || v->tables.back().get() != tp || ch.path.empty() || ch.path[0] >= tp->fields.size()) return;
        const size_t k = ch.path[0];
        const shader::Param p = v->source.params[tp->param[k]];
        const Store store = StoreOf(p.type).first;
        // この欄だけを変えた置き場から、値を読む (欄の型の読み方と範囲の丸めは reflect のもの)。
        ShaderFieldSlots changed = v->slots;
        if (ch.path.size() == 1) {
            reflect::LoadField(tp->fields[k], &changed, ch.after, nullptr, nullptr);
        } else {
            const reflect::PathTarget pt = reflect::Resolve(tp->desc, &changed, nullptr, ch.path);
            if (!pt.field) return;
            reflect::LoadField(*pt.field, pt.owner, ch.after, nullptr, nullptr);
        }
        EditMaterial(*v, ch.label, ch.merge, [&](Material& m) {
            MaterialShaderValue& out = ShaderValueFor(m, p.name);
            if (store == kA) {
                out.image = changed.a[k];
            } else {
                const auto x = FromSlot(changed, store, k);
                out.value = {x[0], x[1], x[2], x[3]};
            }
        });
    };
    return {std::move(block)};
}

}  // namespace

std::function<std::vector<editor::InspectBlock>()> MaterialShaderBlocks(const editor::AssetContentAccess& access) {
    auto view = std::make_shared<View>();
    view->access = access;
    return [view] { return Blocks(view); };
}

}  // namespace rm::game_x_3d
