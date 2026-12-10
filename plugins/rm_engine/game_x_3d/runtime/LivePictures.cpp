#include "rm_engine/game_x_3d/runtime/LivePictures.h"

#include "base/Log.h"

namespace rm::game_x_3d {

space3d::TextureRef LivePictures::Get(const std::string& guid, space3d::Renderer& renderer, game_production::PictureTargets* targets,
                                      const game_production::PictureTargets::AssetBytes& asset) {
    if (!targets || guid.empty()) return nullptr;
    const auto size = targets->SizeOf(guid, asset);
    if (!size) return nullptr;
    const uint32_t w = static_cast<uint32_t>(size->width), h = static_cast<uint32_t>(size->height);
    space3d::TextureRef& t = map_[guid];
    if (t && t->width == w && t->height == h) return t;
    const uint64_t key = (static_cast<uint64_t>(w) << 32) | h;
    if (const auto f = failed_.find(guid); f != failed_.end() && f->second == key) return nullptr;
    std::string err;
    t = renderer.MakeLivePicture(w, h, &err);
    if (!t) {
        log::Warn("映す絵 ({}) をマテリアルに貼れません: {}", guid, err);
        failed_[guid] = key;
    }
    return t;  // (中身は次の Refresh から)
}

void LivePictures::Refresh(ID3D11DeviceContext* ctx, game_production::PictureTargets* targets) {
    if (!ctx || !targets) return;
    for (const auto& [guid, t] : map_) {
        if (!t) continue;
        if (auto* target = targets->Find(guid); target && target->written != 0) space3d::Renderer::CopyLive(ctx, *t, target->texture.Get());
    }
}

void LivePictures::Refresh(ID3D11DeviceContext* ctx, const std::string& guid, ID3D11Texture2D* from) {
    const auto it = map_.find(guid);
    if (!ctx || it == map_.end() || !it->second || !from) return;
    space3d::Renderer::CopyLive(ctx, *it->second, from);
}

}  // namespace rm::game_x_3d
