// 書き出したゲームの 2D の描画 (game_production/runtime/GameDraw.h): ゲームの カメラ (2D) 越しに
// 平面を、2D 空間のレンダラーでウィンドウに描く。物を置く・並べるのはエディターと同じ 1 か所
// (runtime/World2D: スプライトとタイルの層などほかのプラグインの描く物を、Transform 2D の 並び順、
// 次に自分の並び順、次に階層の順に)。画像がなければ色の四角。オフの物は描かない。
// 3D のゲームの上では (DrawOverlay): 「3D の上に重ねる」の カメラ (2D) 越しに、最初のカメラ が
// それならそれ、そうでなければ最初の有効なもの。背景は塗りつぶさない (エディターのゲームビューと同じ)。
// 画面分け・重ねる枠・映す絵 (docs/SPLIT_SCREEN.md) は DrawWith の上に。

#include "rm_engine/game_x_2d/runtime/GameDraw2D.h"

#include "base/Log.h"
#include "platform/Image.h"
#include "core/asset/BakedImage.h"
#include "rm_engine/game_production/runtime/DebugTextDraw.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/PixelView2D.h"
#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/space2d/runtime/Renderer2D.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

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
            pictureRenderer_ = {};
            lowRenderer_ = {};
        }
    }

    // ドットの画面の大きさをログに (変わったときだけ: 書き出しの検査が見る)。
    void TellPixel(const PixelView2D& p) {
        if (p.width == toldPixel_.width && p.height == toldPixel_.height && p.dest.w == toldPixel_.dest.w && p.dest.h == toldPixel_.dest.h) return;
        toldPixel_ = p;
        log::Info("ドットの画面: 小さな絵 {} x {} に描いて {:.0f} x {:.0f} DIP に広げます", p.width, p.height, p.dest.w, p.dest.h);
    }

    // 画面分け・重ねる枠・映す絵 (GameDrawFrame::views: ScreenViews.h) は一覧の順に、カメラ (2D) のものだけ描く。
    // 2D のゲーム (overlay でない): 全部。3D のゲームの上 (overlay): カメラ (2D) の重ねる枠・映す絵・プレイヤーの画面を
    // それぞれの背景で描き、その後で「3D の上に重ねる」の層 (枠も映す絵も無いカメラ) を画面全体に (背景なし)。
    void DrawWith(const game_production::GameDrawFrame& f, bool overlay) {
        Sync(f);
        if (f.registry) drawers_.Sync(*f.registry);
        // 物を置く・並べるのはシーンビューと同じ 1 か所 (World2D)。画像はゲームのアセットから。
        const ImageLookup2D images = [&](const AssetRef& ref) -> const Image2D* {
            const Loaded* img = Image(f, ref);
            return img ? &img->view : nullptr;
        };
        const std::vector<Placed2D> placed = PlaceScene(f.scene, images);
        clock_ += f.dt;
        const auto cameraOf = [&](uint64_t id) -> const Placed2D* {
            for (const Placed2D& p : placed) {
                if (p.active && p.camera && static_cast<uint64_t>(p.id) == id) return &p;  // (オフ: ゲームには出ない)
            }
            return nullptr;
        };
        const game_production::ScreenView whole{.camera = f.camera, .area = {0, 0, f.width, f.height}, .player = 0};
        const std::span<const game_production::ScreenView> views = f.views.empty() ? std::span(&whole, 1) : f.views;
        const bool split = std::count_if(views.begin(), views.end(), [](const game_production::ScreenView& v) { return v.player >= 0; }) > 1;
        for (const game_production::ScreenView& v : views) {
            const Placed2D* cam = cameraOf(v.camera);
            if (overlay) {
                if (cam && (v.inset || !v.target.empty() || (split && v.player >= 0))) DrawView(f, *cam, v, placed, images, false);
                continue;
            }
            if (!cam) {
                if (v.player == 0 && !split && v.target.empty()) {
                    if (!told_) log::Warn("ゲームの設定の「最初のカメラ」がカメラ (2D) の付いた有効なエンティティを指していないので、背景だけを塗ります");
                    told_ = true;
                    f.dc->Clear(D2D1::ColorF(f.background.r, f.background.g, f.background.b, 1));
                }
                continue;
            }
            DrawView(f, *cam, v, placed, images, false);
        }
        if (!overlay) return;
        // 3D の上に重ねる層: 最初のカメラ がそれならそれ、そうでなければ最初のもの。
        const auto layer = [](const Placed2D& p) { return p.active && p.camera && p.camera->overlay && !p.camera->output.inset && p.camera->output.target.Empty(); };
        const Placed2D* eye = nullptr;
        for (const Placed2D& p : placed) {
            if (!layer(p)) continue;
            if (static_cast<uint64_t>(p.id) == f.camera) {
                eye = &p;
                break;
            }
            if (!eye) eye = &p;
        }
        if (eye) DrawView(f, *eye, whole, placed, images, true);  // (3D の絵の上に重ねる層が無ければ何もしない)
    }

    // カメラ `cam` の絵を `v` の所 (映す絵ならその絵) に描く。`layer`: 背景を塗らない (下の絵の上に重ねる)。
    void DrawView(const game_production::GameDrawFrame& f, const Placed2D& cam, const game_production::ScreenView& v, std::span<const Placed2D> placed,
                  const ImageLookup2D& images, bool layer) {
        game_production::PictureTargets::Target* into = nullptr;
        if (!v.target.empty()) {
            into = f.pictures ? f.pictures->Get(v.target, f.asset, f.gfx, f.dc) : nullptr;
            if (!into) return;
        }
        ID2D1DeviceContext* dc = into ? f.pictures->BeginDrawing(*into, f.dc) : f.dc;
        if (!dc) return;
        const game_production::ViewArea area =
            into ? game_production::ViewArea{0, 0, static_cast<float>(into->width), static_cast<float>(into->height)} : v.area;
        if (area.w < 1 || area.h < 1) {
            if (into) f.pictures->EndDrawing(*into);
            return;
        }
        Camera2D seen = *cam.camera;
        seen.size = game_production::WidenedHeight(seen.size, v.wideAspect, area.w / area.h);
        space2d::RenderFrame2D frame;
        frame.viewport = {area.x, area.y, area.w, area.h};
        frame.camera = ViewOf(seen, cam.world, area.h);
        frame.clear = layer ? Color{0, 0, 0, 0} : BackgroundOf(seen, f.background);
        // ドットの画面 (口 kPixelView2DPoint: ドット絵のプラグイン): 小さな絵に描いて広げる。映す絵と 3D の上の層は変えない。
        std::optional<PixelView2D> pixel;
        if (!into && !layer) {
            pixel = AskPixelView(f.registry, {f.settings, frame.camera, frame.viewport, {0, 0, f.width, f.height}, PixelsPerDip(f.dc)});
        }
        ID2D1DeviceContext* low = pixel ? pixelPass_.Begin(dc, pixel->width, pixel->height) : nullptr;
        if (!low) pixel.reset();
        if (pixel) {
            TellPixel(*pixel);
            frame.viewport = {0, 0, static_cast<float>(pixel->width), static_cast<float>(pixel->height)};
            frame.camera = pixel->camera;
        }
        const WorldDraw2DFrame wf{.scene = f.scene,
                                  .placed = placed,
                                  .dc = low ? low : dc,
                                  .generation = generation_,
                                  .images = images,
                                  .asset = f.asset,
                                  .camera = frame.camera,
                                  .viewport = frame.viewport,
                                  .game = true,
                                  .time = clock_,
                                  .animate = true,
                                  .animTime = clock_,
                                  .gfx = &f.gfx,
                                  .playing = true,
                                  .registry = f.registry};
        CollectDraws(wf, drawers_.All(), drawn_);
        sprites_.clear();
        for (const Drawn2D& d : drawn_) sprites_.push_back(d.draw);
        if (pixel) SnapDraws(sprites_, pixel->snap);  // (描くときだけピクセルの格子に)
        frame.sprites = sprites_;
        if (into) {
            pictureRenderer_.Render(dc, frame);
            f.pictures->EndDrawing(*into);
            return;
        }
        // デバッグの線 (デバッグコンソールの lines・rm::Debug): 2D の物だけ、全部の上に (エディターのゲームビューと同じ太さ)。
        debug_.clear();
        if (f.debug) {
            for (const game_production::DebugLine& l : f.debug->Lines()) {
                if (l.space == game_production::DebugSpace::Space2D) debug_.push_back({{l.a.x, l.a.y}, {l.b.x, l.b.y}, l.color, 1.5f});
            }
        }
        dc->PushAxisAlignedClip(D2D1::RectF(area.x, area.y, area.x + area.w, area.y + area.h), D2D1_ANTIALIAS_MODE_ALIASED);  // (枠の外に出さない)
        if (pixel) {
            lowRenderer_.Render(low, frame);
            pixelPass_.End(dc, {area.x, area.y, area.w, area.h}, pixel->dest);
            // デバッグの線と文字は広げた絵の上に、物と同じ場所に見えるカメラで (細いまま)。
            space2d::RenderFrame2D over;
            over.viewport = pixel->dest;
            over.camera = pixel->camera;
            over.camera.zoom *= pixel->dest.h / static_cast<float>(pixel->height);
            over.clear = {0, 0, 0, 0};
            frame = over;
        }
        frame.debug = debug_;
        renderer_.Render(dc, frame);
        // スクリプトの rm::Debug::Text (2D): 全部の上に (デバッグコンソールの lines script のとき)。
        if (f.debug) {
            const space2d::ScreenRect sr = frame.viewport;
            texts_.Draw(f.gfx, dc, f.debug->Texts(), game_production::DebugSpace::Space2D,
                        [&](Vec3 p) { return std::optional<Vec2>(space2d::ToScreen(frame.camera, sr, {p.x, p.y})); });
        }
        dc->PopAxisAlignedClip();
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
    space2d::Renderer2D pictureRenderer_;  // 映す絵に描く (別の描き場: PictureTargets::BeginDrawing)
    space2d::Renderer2D lowRenderer_;      // ドットの画面の小さな絵に描く (別の描き場: PixelPass2D)
    PixelPass2D pixelPass_;
    PixelView2D toldPixel_;  // (ログに出した小さな絵の大きさ: 変わったときだけ出す)
    uint64_t generation_ = 0;
    ID2D1DeviceContext* dc_ = nullptr;
    std::unordered_map<std::string, Loaded> images_;
    WorldDrawers2D drawers_;  // ほかのプラグインの描き手 (タイルの層)
    double clock_ = 0;        // (描き手の時計: 進んだ秒の和)
    std::vector<Drawn2D> drawn_;
    std::vector<space2d::SpriteDraw> sprites_;
    std::vector<space2d::Line2D> debug_;
    game_production::DebugTextPainter texts_;  // rm::Debug::Text (2D)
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
