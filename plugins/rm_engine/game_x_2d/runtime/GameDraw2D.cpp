// 書き出したゲームの 2D の描画 (game_production/runtime/GameDraw.h): ゲームの カメラ (2D) 越しに
// 平面を、2D 空間のレンダラーでウィンドウに描く。物を置く・並べるのはエディターと同じ 1 か所
// (runtime/World2D: スプライトとタイルの層などほかのプラグインの描く物を、Transform 2D の 並び順、
// 次に自分の並び順、次に階層の順に)。画像がなければ色の四角。オフの物は描かない。
// 3D のゲームの上では (DrawOverlay): 「3D の上に重ねる」の カメラ (2D) 越しに、最初のカメラ が
// それならそれ、そうでなければ最初の有効なもの。背景は塗りつぶさない (エディターのゲームビューと同じ)。

#include "rm_engine/game_x_2d/runtime/GameDraw2D.h"

#include "base/Log.h"
#include "platform/Image.h"
#include "core/asset/BakedImage.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/space2d/runtime/Renderer2D.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

#include <algorithm>
#include <format>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::game_x_2d {

using asset::BakedImageInfo;
using asset::kMaxImageSize;
using asset::ReadBakedImage;
using asset::WriteBakedImage;

namespace {

class Draw2D final : public game_production::GameDrawer {
public:
    void Draw(const game_production::GameDrawFrame& f) override { DrawWith(f, false); }
    void DrawOverlay(const game_production::GameDrawFrame& f) override { DrawWith(f, true); }

    // 裏で読んだシーンの画像を、描くときと同じ置き方 (PlaceScene) と Image で先に読んでおく (時間まで。後の物は次のフレーム)。
    game_production::PrepareCount Prepare(const game_production::GameDrawFrame& f, double until) override {
        Sync(f);
        game_production::PrepareCount n;
        std::unordered_set<std::string> seen;
        const ImageLookup2D images = [&](const AssetRef& ref) -> const Image2D* {
            if (ref.Empty() || !seen.insert(ref.guid).second) return nullptr;
            ++n.total;
            if (!images_.contains(ref.guid) && game_production::LoadClock() >= until) return nullptr;
            ++n.done;
            const Loaded* img = Image(f, ref);
            return img ? &img->view : nullptr;
        };
        (void)PlaceScene(f.scene, images);
        return n;
    }

private:
    // デバイスが作り直された (または別の dc): ビットマップは捨てる。
    void Sync(const game_production::GameDrawFrame& f) {
        if (generation_ != f.gfx.Generation() || dc_ != f.dc) {
            generation_ = f.gfx.Generation();
            dc_ = f.dc;
            images_.clear();
            renderer_ = {};
        }
    }

    void DrawWith(const game_production::GameDrawFrame& f, bool overlay) {
        Sync(f);
        if (f.registry) drawers_.Sync(*f.registry);
        // 物を置く・並べるのはシーンビューと同じ 1 か所 (World2D)。画像はゲームのアセットから。
        const ImageLookup2D images = [&](const AssetRef& ref) -> const Image2D* {
            const Loaded* img = Image(f, ref);
            return img ? &img->view : nullptr;
        };
        const std::vector<Placed2D> placed = PlaceScene(f.scene, images);
        std::optional<std::pair<Camera2D, space2d::Mat3>> eye, firstOverlay;
        for (const Placed2D& p : placed) {
            if (!p.active || !p.camera) continue;  // オフ: ゲームには出ない
            if (static_cast<uint64_t>(p.id) == f.camera && (!overlay || p.camera->overlay)) eye.emplace(*p.camera, p.world);
            if (overlay && p.camera->overlay && !firstOverlay) firstOverlay.emplace(*p.camera, p.world);
        }
        if (overlay) {
            if (!eye) eye = firstOverlay;
            if (!eye) return;  // 3D の絵の上に重ねる層はない
        }
        if (!eye) {
            if (!told_) log::Warn("ゲームの設定の「最初のカメラ」がカメラ (2D) の付いた有効なエンティティを指していないので、背景だけを塗ります");
            told_ = true;
            f.dc->Clear(D2D1::ColorF(f.background.r, f.background.g, f.background.b, 1));
            return;
        }
        space2d::RenderFrame2D frame;
        frame.viewport = {0, 0, f.width, f.height};
        frame.camera = ViewOf(eye->first, eye->second, f.height);
        frame.clear = overlay ? Color{0, 0, 0, 0} : BackgroundOf(eye->first, f.background);
        const WorldDraw2DFrame wf{.scene = f.scene,
                                  .placed = placed,
                                  .dc = f.dc,
                                  .generation = generation_,
                                  .images = images,
                                  .asset = f.asset,
                                  .camera = frame.camera,
                                  .viewport = frame.viewport,
                                  .game = true,
                                  .time = clock_ += f.dt,
                                 .animate = true,
                                 .animTime = clock_};
        CollectDraws(wf, drawers_.All(), drawn_);
        sprites_.clear();
        for (const Drawn2D& d : drawn_) sprites_.push_back(d.draw);
        frame.sprites = sprites_;
        // デバッグの線 (デバッグコンソールの lines・rm::Debug): 2D の物だけ、全部の上に (エディターのゲームビューと同じ太さ)。
        debug_.clear();
        if (f.debug) {
            for (const game_production::DebugLine& l : f.debug->Lines()) {
                if (l.space == game_production::DebugSpace::Space2D) debug_.push_back({{l.a.x, l.a.y}, {l.b.x, l.b.y}, l.color, 1.5f});
            }
        }
        frame.debug = debug_;
        renderer_.Render(f.dc, frame);
    }

    // ゲームのアセットから読んだ画像: ビットマップ、ファイル自身の大きさ、くっきり。
    struct Loaded {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        uint32_t width = 0, height = 0;
        bool sharp = false;
        Image2D view;  // (描く側に見せる形)
    };

    // アセット id が指す画像を、ゲームのアセットから一度だけ読む (null: 色の四角)。
    // ベイク済み (BakedImage: 大きさと取り込みの設定つきのファイル) か、そのままの画像ファイル。
    const Loaded* Image(const game_production::GameDrawFrame& f, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        auto [it, made] = images_.try_emplace(ref.guid);
        Loaded& m = it->second;
        if (made) {
            std::string err;
            const auto bytes = f.asset(ref);
            const auto baked = bytes ? ReadBakedImage(*bytes, &err) : std::nullopt;
            if (baked) {
                const BakedImageInfo& info = baked->info;
                const uint32_t most = info.maxSize > 0 ? std::min(info.maxSize, kMaxImageSize) : kMaxImageSize;
                const auto pixels = platform::DecodeImage(f.gfx.Wic(), std::span(reinterpret_cast<const uint8_t*>(baked->picture.data()), baked->picture.size()),
                                                          platform::PixelOrder::PremultipliedBgra, {most, most}, &err);
                if (pixels) m.bitmap = platform::BitmapFromImage(f.dc, *pixels);
                if (pixels && !m.bitmap) err = "Direct2D のビットマップにできませんでした";
                if (m.bitmap) {
                    m.width = info.width > 0 ? info.width : pixels->width;  // (ベイクしていない画像: そのピクセル数)
                    m.height = info.height > 0 ? info.height : pixels->height;
                    m.sharp = info.sharp;
                    m.view = {m.bitmap.Get(), m.width, m.height, m.sharp};
                    log::Info("画像を読みました: {} ({} x {}{}{})", ref.guid, m.width, m.height, m.sharp ? "・くっきり" : "",
                              pixels->width != m.width ? std::format("・{} x {} に縮めて", pixels->width, pixels->height) : std::string());
                }
            }
            if (!bytes) {
                log::Warn("画像がゲームに入っていないので四角で描きます ({})", ref.guid);
            } else if (!m.bitmap) {
                log::Warn("画像を読めないので四角で描きます ({}): {}", ref.guid, err);
            }
        }
        return m.bitmap ? &m : nullptr;
    }

    space2d::Renderer2D renderer_;
    uint64_t generation_ = 0;
    ID2D1DeviceContext* dc_ = nullptr;
    std::unordered_map<std::string, Loaded> images_;
    WorldDrawers2D drawers_;  // ほかのプラグインの描き手 (タイルの層)
    double clock_ = 0;        // (描き手の時計: 進んだ秒の和)
    std::vector<Drawn2D> drawn_;
    std::vector<space2d::SpriteDraw> sprites_;
    std::vector<space2d::Line2D> debug_;
    bool told_ = false;
};

}  // namespace

std::unique_ptr<game_production::GameDrawer> CreateGameDraw2D() { return std::make_unique<Draw2D>(); }

namespace {

// 書き出したゲームがこのプラグインについて登録するもの (生成した main が下の C の名前で呼ぶ):
// エディターにもあるランタイムの部分と、描画役 (エディターは代わりにシーンビューを持つ)。
void RegisterForGame(RuntimeRegistry& registry) {
    RegisterRuntime(registry);
    static const game_production::GameDrawInfo kDraw{"2d", 10, &CreateGameDraw2D};
    registry.Contribute(game_production::kGameDrawPoint, kDraw);
}

}  // namespace

}  // namespace rm::game_x_2d

RM_RUNTIME_ENTRY(rm_engine, game_x_2d, rm::game_x_2d::RegisterForGame)
