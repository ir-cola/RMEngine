#include "rm_engine/game_x_3d/runtime/MaterialShaders.h"

#include "base/Log.h"

#include <algorithm>

namespace rm::game_x_3d {

namespace {

// コンソールは 1 行目だけを出す: コンパイラーのメッセージを 1 行に (SkyPainter と同じ)。
std::string OneLine(std::string s) {
    std::erase(s, '\r');
    std::replace(s.begin(), s.end(), '\n', ' ');
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

}  // namespace

const LoadedMaterialShader* MaterialShaders::Get(space3d::Renderer& renderer, const AssetRef& ref, const Sources& sources) {
    if (ref.Empty() || !renderer.Ready()) return nullptr;
    Entry& e = entries_[ref.guid];
    const bool first = !e.tried;
    if (first || (sources.readEvery >= 0 && sources.now - e.readAt >= sources.readEvery)) {
        e.readAt = sources.now;
        e.code = sources.code ? sources.code(ref) : std::nullopt;
    }
    e.tried = true;
    // 中身が変わらなければ、そのまま (物ごと・フレームごとに呼ばれる)。
    if (!first && e.code == e.built) return e.loaded ? &*e.loaded : nullptr;
    e.built = e.code;
    e.loaded.reset();
    const std::string fileName = sources.name ? sources.name(ref) : ref.guid;
    if (!e.code) {
        if (told_.insert("missing:" + ref.guid).second) log::Warn("マテリアルのシェーダー「{}」が見つからないので、エンジンの塗りで描きます", fileName);
        return nullptr;
    }
    space3d::MaterialShaderSource source = space3d::ParseMaterialShader(*e.code);
    if (!source.problems.empty()) {
        if (told_.insert("problems:" + *e.code).second) {
            for (const space3d::MaterialShaderProblem& p : source.problems) {
                if (p.line > 0) {
                    log::Warn("マテリアルのシェーダー「{}」の {} 行目: {}", fileName, p.line, space3d::Message(p));
                } else {
                    log::Warn("マテリアルのシェーダー「{}」: {}", fileName, space3d::Message(p));
                }
            }
        }
        return nullptr;
    }
    const std::string hlsl = space3d::AssembleMaterial(source, fileName);
    std::string error;
    auto program = renderer.MakeMaterial(hlsl, &error);  // (同じテキストは 2 度コンパイルしない: Renderer が覚えている)
    if (!program) {
        if (told_.insert("compile:" + hlsl).second) log::Warn("マテリアルのシェーダー「{}」を作れません: {}", fileName, OneLine(error));
        return nullptr;
    }
    e.loaded = LoadedMaterialShader{std::move(source), std::move(program)};
    return &*e.loaded;
}

void MaterialShaders::Clear() {
    entries_.clear();
    told_.clear();
}

void ApplyMaterialShader(space3d::DrawMaterial& d, const Material& m, const LoadedMaterialShader& s, const MaterialShaderPictureSource& picture) {
    d.shader = {};
    d.shader.program = s.program;
    std::array<float, 4> given{};
    d.shader.values = space3d::PackMaterialValues(s.source, [&](std::string_view name) -> const std::array<float, 4>* {
        const MaterialShaderValue* v = ShaderValueOf(m, name);
        if (!v) return nullptr;
        given = {v->value.r, v->value.g, v->value.b, v->value.a};
        return &given;
    });
    size_t index = 0;
    for (const shader::Param& p : s.source.params) {
        if (!shader::IsTexture(p.type)) continue;
        if (index >= d.shader.textures.size()) break;
        const MaterialShaderValue* v = ShaderValueOf(m, p.name);
        if (v && !v->image.Empty() && picture) d.shader.textures[index] = picture(p, v->image, index);
        ++index;
    }
}

}  // namespace rm::game_x_3d
