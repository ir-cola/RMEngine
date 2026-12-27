#include "rm_engine/game_x_3d/editor/MaterialEditor.h"
#include "rm_engine/game_x_3d/editor/MaterialShaderFields.h"
#include "rm_engine/game_x_3d/editor/MaterialThumbnail.h"
#include "rm_engine/game_x_3d/editor/MaterialView.h"

#include "editor/assets/AssetFileType.h"
#include "editor/assets/Thumbnails.h"
#include "editor/lang/Lang.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/game_x_3d/runtime/MaterialShaders.h"
#include "rm_engine/space3d/editor/Thumbnail.h"
#include "rm_engine/space3d/runtime/Primitives.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace rm::game_x_3d {

std::shared_ptr<PreparedMaterial> PrepareMaterial(std::string_view bytes, const editor::AssetFinder& find, uint32_t size, std::string* error) {
    auto mat = ReadMaterial(bytes, error);
    if (!mat) return nullptr;
    auto p = std::make_shared<PreparedMaterial>();
    p->material = std::move(*mat);
    const auto pictures = MaterialPictures(p->material);
    for (size_t slot = 0; slot < pictures.size(); ++slot) {
        if (pictures[slot].image.Empty()) continue;
        const std::filesystem::path at = find(pictures[slot].image.guid);
        if (!at.empty()) p->pictures[slot] = space3d::LoadThumbnailPicture(at, pictures[slot].srgb, size);
    }
    if (!p->material.shader.Empty()) {
        const std::filesystem::path at = find(p->material.shader.guid);
        if (!at.empty()) {
            p->shaderCode = platform::ReadFileBytes(at, nullptr);
            p->shaderName = PathToUtf8(at.filename().wstring());
        }
        if (p->shaderCode) {
            for (const shader::Param& param : space3d::ParseMaterialShader(*p->shaderCode).params) {
                if (!shader::IsTexture(param.type)) continue;
                const MaterialShaderValue* v = ShaderValueOf(p->material, param.name);
                if (!v || v->image.Empty()) continue;
                const std::filesystem::path pic = find(v->image.guid);
                if (pic.empty()) continue;
                if (auto loaded = space3d::LoadThumbnailPicture(pic, param.type == shader::ParamType::Texture, size)) {
                    p->shaderPictures.emplace_back(v->image.guid, std::move(*loaded));
                }
            }
        }
    }
    return p;
}

space3d::DrawMaterial LookOf(space3d::Renderer& renderer, const PreparedMaterial& p) {
    std::array<space3d::TextureRef, space3d::kPictureSlots> textures;
    for (size_t slot = 0; slot < textures.size(); ++slot) {
        std::string ignored;  // (読めない絵: それなしで描く)
        if (p.pictures[slot]) textures[slot] = renderer.UploadTexture(p.pictures[slot]->pixels, &ignored, p.pictures[slot]->sampling);
    }
    // シーンビューとゲームと同じ道 (MaterialLook)。球は 0 番の材質で塗る。
    space3d::DrawMaterial look = MaterialLook(p.material, [&](const MaterialPicture&, size_t slot) { return textures[slot]; });
    // シェーダー: シーンビューとゲームと同じ道 (MaterialShaders)。間違いはシーンビューが知らせる (ここは黙ってエンジンの塗り)。
    if (p.shaderCode) {
        const space3d::MaterialShaderSource source = space3d::ParseMaterialShader(*p.shaderCode);
        std::string ignored;
        auto program = source.problems.empty() ? renderer.MakeMaterial(space3d::AssembleMaterial(source, p.shaderName), &ignored) : nullptr;
        if (program) {
            ApplyMaterialShader(look, p.material, LoadedMaterialShader{source, std::move(program)},
                                [&](const shader::Param&, const AssetRef& image, size_t) -> space3d::TextureRef {
                                    for (const auto& [guid, pic] : p.shaderPictures) {
                                        if (guid == image.guid) return renderer.UploadTexture(pic.pixels, &ignored, pic.sampling);
                                    }
                                    return nullptr;
                                });
        }
    }
    return look;
}

namespace {

std::shared_ptr<void> PrepareMaterialThumbnail(const std::filesystem::path& file, const editor::AssetFinder& find, uint32_t size,
                                               std::string* error) {
    const auto bytes = platform::ReadFileBytes(file, error);
    return bytes ? PrepareMaterial(*bytes, find, size, error) : nullptr;
}

bool DrawMaterialThumbnail(platform::Gfx& gfx, const void* prepared, uint32_t size, platform::Image& out, std::string* error) {
    const auto& p = *static_cast<const PreparedMaterial*>(prepared);
    space3d::Renderer* renderer = space3d::ThumbnailRenderer(gfx, error);
    if (!renderer) return false;
    const space3d::GpuMesh* sphere = renderer->ShapeOf(space3d::Shape::Sphere);
    if (!sphere) {
        if (error) *error = "球を用意できませんでした";
        return false;
    }
    const space3d::DrawMaterial look = LookOf(*renderer, p);
    return space3d::RenderThumbnail(gfx, *renderer, *sphere, std::span<const space3d::DrawMaterial>(&look, 1), size, out, error);
}

}  // namespace

void RegisterMaterialEditor(editor::PluginRegistry& registry) {
    using editor::TrKey;
    static const editor::AssetFileType kMaterialFile{
        .extension = kMaterialExtension,
        .kind = kMaterialKind,
        .type = &reflect::TypeOf<Material>,
        .label = TrKey(L"マテリアル"),
        .newName = TrKey(L"新しいマテリアル"),
        .folder = "Materials",
        .note = TrKey(L"メッシュの「マテリアル」の欄に入れると、その見た目で描きます。変えるとすぐシーンビューに出ます。Ctrl+Z で戻せます"),
        .more = &MaterialShaderBlocks,  // (「シェーダー」の .rmshader が宣言する欄)
    };
    registry.Contribute(editor::kAssetFileTypePoint, kMaterialFile);
    static const editor::ThumbnailMaker kMaterialThumbnail{.kind = asset::Kind::Other,
                                                           .prepare = nullptr,
                                                           .draw = &DrawMaterialThumbnail,
                                                           .extension = kMaterialExtension,
                                                           .prepareWith = &PrepareMaterialThumbnail};
    registry.Contribute(editor::kThumbnailPoint, kMaterialThumbnail);
    RegisterMaterialView(registry);  // アセットのプレビュー: 球を回して見る
}

}  // namespace rm::game_x_3d
