// 書き出したゲームの 3D 描画 (game_production/runtime/GameDraw.h): ゲームのカメラ越しの
// シーンを、3D 空間のレンダラーでウィンドウに描く。
//
// 3D モデル (メッシュ) を持つ物は、書き出しで焼いたモデル (MeshBake: エディターと同じように
// 読み、このエンジンの形にしたもの) と、GPU が読める形の画像 (DDS: BC7 が無い GPU では
// RGBA にする) で描く。または 形 (箱, 球 ...) で描く。モデルが読めないときは箱で描く。
// メッシュのマテリアルの欄 (.rmmat: Material.h) は、書き出しが焼いたファイルとその絵 (DDS) で、エディターと
// 同じ MaterialLook / MeshMaterials を通して描く。
// メッシュ の無い物は描かない (エディターでは印で出る)。ライト、環境光、影、カメラ、シーンの
// 空 (SkyPaint.h: エディターと同じ描き手)、オフの物は、エディターのゲームビューと同じ。
// 骨のあるモデルは、その骨とクリップ (焼いた .rmmesh の SKEL / SKIN / ANIM) を GPU の形の隣に持ち、姿勢を
// 口 rm_engine.game_x_3d.mesh_pose に尋ねる (MeshPose.h: エディターのビューと同じ ApplyPoses)。

#include "rm_engine/game_x_3d/runtime/GameDraw3D.h"

#include "base/Log.h"
#include "core/asset/BakedImage.h"
#include "platform/Image.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/game_production/runtime/DebugTextDraw.h"
#include "rm_engine/game_production/runtime/GameDraw.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Finish.h"
#include "rm_engine/game_x_3d/runtime/GraphicsOptions.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/ReflectionProbe.h"
#include "rm_engine/game_x_3d/runtime/LivePictures.h"
#include "rm_engine/game_x_3d/runtime/MadeMeshes.h"
#include "rm_engine/game_x_3d/runtime/Material.h"
#include "rm_engine/game_x_3d/runtime/MaterialShaders.h"
#include "rm_engine/game_x_3d/runtime/MeshPose.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "rm_engine/game_x_3d/runtime/SkyPaint.h"
#include "rm_engine/game_x_3d/runtime/WorldDraw.h"
#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"
#include "rm_engine/space3d/runtime/BlockCompress.h"
#include "rm_engine/space3d/runtime/MeshBake.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/Texture.h"
#include "rm_engine/space3d/runtime/TextureFile.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <dxgi.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rm::game_x_3d {

namespace {

class Draw3D final : public game_production::GameDrawer {
    // (先に: RenderView の引数) 画面 (ScreenView) ごとのもの: 描き手 (0 番目は renderer_)、その絵と Direct2D のビットマップ、空、仕上げ、パーティクル。
    struct ViewPicture {
        space3d::Renderer own;
        ID3D11Texture2D* picture = nullptr;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        SkyPainter sky;
        SkyLook look;  // このフレームのもの (レンダラーが雨 / 雪を読む)
        std::optional<space3d::PostSettings> post;  // このフレームの仕上げ (RenderFrame::post が指す)
        LutReader lut;                              // 仕上げの色の表 (.cube)
        std::vector<std::unique_ptr<WorldDrawer>> drawers;  // 他のプラグインの世界への描画 (WorldDraw.h)。最初のフレームで作る
        bool drawersMade = false;
        std::vector<space3d::ExtraDraw> extras;
        std::vector<space3d::ExtraDraw> overlays;  // 仕上げの後に描くもの (WorldDrawer::PrepareOverlays)
    };

public:
    void Draw(const game_production::GameDrawFrame& f) override {
        const Color bg = f.background;
        if (!Start(f)) {
            f.dc->Clear(D2D1::ColorF(bg.r, bg.g, bg.b, 1));
            return;
        }
        // 何をどこに描くか (ScreenViews.h)。無ければ ゲームのカメラ をウィンドウ全体に (前と同じ)。
        const game_production::ScreenView whole{.camera = f.camera, .area = {0, 0, f.width, f.height}, .player = 0};
        const std::span<const game_production::ScreenView> views = f.views.empty() ? std::span(&whole, 1) : f.views;
        const bool split = std::count_if(views.begin(), views.end(), [](const game_production::ScreenView& v) { return v.player >= 0; }) > 1;
        seconds_ += f.dt;  // (空が動くもとになる時間: 1 フレームに 1 回)
        Build(f);
        live_.Refresh(f.gfx.D3DContext(), f.pictures);  // (前のフレームと 2D の描き手が描いた映す絵)
        bool reported = false;
        for (size_t i = 0; i < views.size(); ++i) {
            const game_production::ScreenView& v = views[i];
            const auto cam = cameras_.find(static_cast<int>(v.camera));
            if (cam == cameras_.end()) {
                // ゲームのカメラが 3D のカメラでない (分けていない画面だけ: 前と同じく背景を塗って知らせる)。
                if (v.player == 0 && !split && v.target.empty()) {
                    if (!told_) log::Warn("ゲームの設定の「最初のカメラ」がカメラの付いた有効なエンティティを指していないので、背景だけを塗ります");
                    told_ = true;
                    f.dc->Clear(D2D1::ColorF(bg.r, bg.g, bg.b, 1));
                }
                continue;  // (2D のカメラ・カメラの無い枠: ほかの描き手か、黒いまま)
            }
            if (i >= pictures3d_.size()) pictures3d_.push_back(std::make_unique<ViewPicture>());
            ViewPicture& pic = *pictures3d_[i];
            space3d::Renderer* r = i == 0 ? &renderer_ : &pic.own;
            if (i > 0 && !pic.own.Ready()) {
                std::string err;
                if (!pic.own.Init(f.gfx.D3D(), &err)) continue;
            }
            if (RenderView(f, v, cam->second, pic, *r) && !reported && v.target.empty()) {
                ReportSeen(posers_, owners_, r->MeshScreenSizes());  // (遠い物の姿勢を間引く: 最初の画面の大きさで)
                reported = true;
            }
        }
    }

    // `v` を `eye` のカメラで描く (映す絵: その絵に。ほかは f.dc の枠に)。true: 描いた。
    bool RenderView(const game_production::GameDrawFrame& f, const game_production::ScreenView& v, const std::pair<Camera, space3d::Mat4>& eye,
                    ViewPicture& pic, space3d::Renderer& renderer) {
        float dpiX = 96, dpiY = 96;
        f.dc->GetDpi(&dpiX, &dpiY);
        game_production::PictureTargets::Target* target = nullptr;
        space3d::RenderFrame frame;
        if (!v.target.empty()) {
            target = f.pictures ? f.pictures->Get(v.target, f.asset, f.gfx, f.dc) : nullptr;
            if (!target) return false;
            frame.width = target->width;
            frame.height = target->height;
        } else {
            if (v.area.w < 1 || v.area.h < 1) return false;
            frame.width = static_cast<uint32_t>(std::max(1.f, std::round(v.area.w * dpiX / 96.f)));
            frame.height = static_cast<uint32_t>(std::max(1.f, std::round(v.area.h * dpiY / 96.f)));
        }
        const float aspect = static_cast<float>(frame.width) / static_cast<float>(std::max(1u, frame.height));
        if (!target) {  // (描く細かさ: 小さく描いて、下の DrawBitmap が枠いっぱいに引き伸ばす)
            const int percent = RenderScaleOf(f.settings ? f.settings->graphics : game_production::GraphicsSettings{}, f.options);
            frame.width = ScaledPixels(frame.width, percent);
            frame.height = ScaledPixels(frame.height, percent);
            if (std::exchange(renderScale_, percent) != percent) log::Info("3D を描く細かさ: 画面の {}% ({} x {} ピクセル)", percent, frame.width, frame.height);
        }
        Camera seen = eye.first;  // (分けた細い枠: 見える範囲を広げる - カメラの値は変えない)
        seen.fieldOfView = game_production::WidenedFov(seen.fieldOfView, v.wideAspect, aspect);
        seen.orthographicSize = game_production::WidenedHeight(seen.orthographicSize, v.wideAspect, aspect);
        frame.view = space3d::ViewFromWorld(eye.second);
        frame.projection = ProjectionOf(seen, aspect);
        frame.clear = BackgroundOf(eye.first, f.background);
        frame.boxes = boxes_;
        frame.ambient = ambient_;
        frame.shadows = true;
        // 仕上げ (トーンマップ・露出): カメラが上書きしていればカメラの、でなければシーンの (エディターのゲームビューと同じ)。
        const Finish* finish = FinishOf(&eye.first, f.scene);
        pic.post = finish ? PostSettingsOf(*finish) : std::nullopt;
        if (pic.post) {
            LutReader::Sources sources;
            sources.text = [&](const AssetRef& ref) { return f.asset(ref); };
            sources.name = [](const AssetRef& ref) { return ref.guid; };
            sources.readEvery = -1;  // ゲームのファイルは変わらない
            pic.post->lut = pic.lut.Read(finish->color.lut, sources);
        }
        frame.post = pic.post ? &*pic.post : nullptr;
        frame.dt = f.dt;
        frame.lodBias = LodBiasOf(f.settings ? f.settings->graphics : game_production::GraphicsSettings{}, f.options);  // (自動の LOD の全体の細かさ)
        frame.time = static_cast<float>(seconds_);  // (材質のシェーダーの i.time: ゲームの時間)
        // シーンの 空 は何よりも後ろ (時間はゲームのもの。雲が流れる)。光を空に合わせる。
        frameLights_ = lights_;
        const Sky* sky = f.scene.Setting<Sky>();
        if (sky && sky->kind != SkyKind::None) {
            pic.look = LookOf(*sky, seconds_, SkyWeatherOf(f.registry, f.scene, seconds_, Vec3{eye.second.m[3][0], eye.second.m[3][1], eye.second.m[3][2]}));  // (その雲: 天候のもの)
            SkyPainter::Sources sources;
            sources.picture = [&](const AssetRef& ref) { return PictureOf(f, ref); };
            sources.code = [&](const AssetRef& ref) { return f.asset(ref); };
            sources.name = [](const AssetRef& ref) { return ref.guid; };
            sources.readEvery = -1;  // ゲームのファイルは変わらない
            frame.sky = pic.sky.Prepare(renderer, *sky, pic.look, sources);
            FollowSky(pic.look, frameLights_, frame.ambient);
        }
        frame.lights = frameLights_;
        // 反射プローブ: 「ファイルから」は焼いた絵を、この描き手の GPU に置いたもの。
        frameProbes_.assign(probes_.begin(), probes_.end());
        for (size_t i = 0; i < frameProbes_.size(); ++i) {
            if (frameProbes_[i].update == space3d::ProbeUpdate::File) frameProbes_[i].baked = BakedProbeOf(f, renderer, probeFiles_[i]);
        }
        frame.probes = frameProbes_;
        // エンティティの部品でないメッシュ (地形: WorldMeshes.h。エディターのビューと同じ WorldMeshSet)。このカメラから。
        WorldMeshesFrame mf{
            .scene = f.scene,
            .renderer = renderer_,
            .world = [this](int id) -> const space3d::Mat4* {
                const auto it = shown_.find(id);
                return it != shown_.end() ? &it->second : nullptr;
            },
            .asset = f.asset,
            .name = [](const AssetRef& ref) { return ref.guid; },
            .material = [this, &f](const AssetRef& ref) { return MaterialOf(f, ref); },
            .model = [this, &f](const AssetRef& ref) -> std::optional<WorldModel> {
                const Model* m = ModelOf(f, ref);
                if (!m) return std::nullopt;
                return WorldModel{m->gpu, m->materials};
            },
            .plain = kPlainShapeColor,
            .now = seconds_,
            .seconds = seconds_,
            .assetsChange = false,  // (ゲームのファイルは変わらない)
            .view = frame.view,
            .projection = frame.projection,
            .viewHeight = static_cast<float>(frame.height),
            .grass = GrassOf(f.settings ? f.settings->graphics : game_production::GraphicsSettings{}, f.options),  // (地形の草の量)
            .registry = f.registry,
            .path = f.file,
        };
        worldMeshSet_.Prepare(mf, worldMeshes_, worldBundles_, worldPatches_);
        // 他のプラグインが世界に自分で描くもの (パーティクル: WorldDraw.h)。画面ごとに 1 組。
        if (!pic.drawersMade && f.registry) {
            pic.drawersMade = true;
            for (const auto& d : f.registry->Contributions<WorldDrawInfo>(kWorldDrawPoint)) {
                if (d.item->create) pic.drawers.push_back(d.item->create());
            }
        }
        pic.extras.clear();
        pic.overlays.clear();
        if (!pic.drawers.empty()) {
            WorldDrawFrame wf{f.scene, f.gfx,
                              [this](int id) -> const space3d::Mat4* {
                                  const auto it = shown_.find(id);
                                  return it != shown_.end() ? &it->second : nullptr;
                              },
                              f.dt, true, {}, f.asset, nullptr, f.registry};
            wf.seconds = seconds_;
            wf.sky = sky && sky->kind != SkyKind::None ? &pic.look : nullptr;
            wf.model = [this](int id) -> const space3d::GpuMesh* {
                const auto it = drawnWith_.find(id);
                return it != drawnWith_.end() ? it->second : nullptr;
            };
            wf.shape = [this](space3d::Shape s) { return renderer_.ShapeOf(s); };
            wf.worldMeshes = worldMeshes_;
            // それらがフレームに足すもの (天候: 向きの地図、濡れ)。そのあと、それらが描くもの。
            for (const auto& d : pic.drawers) {
                FrameAdditions add;
                d->PrepareFrame(wf, add);
                if (frame.mapDirections.empty() && !add.mapDirections.empty()) {
                    frame.mapDirections = add.mapDirections;
                    frame.mapShapes = add.mapShapes;
                    frame.mapMovingOnly = add.mapMovingOnly;
                    frame.mapReach = add.mapReach;
                    frame.mapMemory = add.mapMemory;
                }
                if (!frame.surface) frame.surface = add.surface;
                if (frame.solids.empty()) frame.solids = add.solids;
                if (!(frame.fog.a > 0)) frame.fog = add.fog;
            }
            for (const auto& d : pic.drawers) d->Prepare(wf, pic.extras);
            for (const auto& d : pic.drawers) d->PrepareOverlays(wf, pic.overlays);
        }
        frame.extras = pic.extras;
        frame.overlays = pic.overlays;
        frameMeshes_.assign(meshes_.begin(), meshes_.end());  // (骨の姿勢をつけたエンティティの物: owners_ と同じ並び)
        frameMeshes_.insert(frameMeshes_.end(), worldMeshes_.begin(), worldMeshes_.end());  // (持ち主のエンティティは無い)
        frame.meshes = frameMeshes_;
        frame.bundles = worldBundles_;
        frame.patches = worldPatches_;
        // デバッグの線 (デバッグコンソールの lines・rm::Debug): 3D の物だけ。手前に物がある所は薄く (エディターのゲームビューと同じ)。
        debugLines_.clear();
        if (f.debug && !target) {  // (映す絵には描かない)
            for (const game_production::DebugLine& l : f.debug->Lines()) {
                if (l.space != game_production::DebugSpace::Space3D) continue;
                debugLines_.push_back({l.a, l.color});
                debugLines_.push_back({l.b, l.color});
            }
        }
        frame.debugLines = debugLines_;
        f.dc->Flush();  // 先に Direct2D の描画、そのあと Direct3D の絵
        ID3D11Texture2D* picture = renderer.Render(f.gfx.D3DContext(), frame);
        if (!picture) return false;
        if (target) {
            // 映す絵: その絵に写す (同じ大きさ)。同じフレームのマテリアルにも。
            f.gfx.D3DContext()->CopyResource(target->texture.Get(), picture);
            target->written = f.pictures->Frame();
            live_.Refresh(f.gfx.D3DContext(), v.target, target->texture.Get());
            return true;
        }
        if (picture != pic.picture || !pic.bitmap) {
            pic.bitmap.Reset();
            Microsoft::WRL::ComPtr<IDXGISurface> surface;
            if (FAILED(picture->QueryInterface(IID_PPV_ARGS(&surface)))) return false;
            const D2D1_BITMAP_PROPERTIES1 props =
                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpiX, dpiY);
            if (FAILED(f.dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, &pic.bitmap))) return false;
            pic.picture = picture;
        }
        f.dc->DrawBitmap(pic.bitmap.Get(), D2D1::RectF(v.area.x, v.area.y, v.area.x + v.area.w, v.area.y + v.area.h));
        // スクリプトの rm::Debug::Text (3D): 絵の上の、映した所に (デバッグコンソールの lines script のとき)。
        if (f.debug) {
            const space3d::Mat4 viewProjection = frame.projection * frame.view;
            const game_production::ViewArea a = v.area;
            f.dc->PushAxisAlignedClip(D2D1::RectF(a.x, a.y, a.x + a.w, a.y + a.h), D2D1_ANTIALIAS_MODE_ALIASED);
            texts_.Draw(f.gfx, f.dc, f.debug->Texts(), game_production::DebugSpace::Space3D, [&](Vec3 p) -> std::optional<Vec2> {
                const std::optional<Vec3> ndc = space3d::ProjectToNdc(viewProjection, p);
                if (!ndc) return std::nullopt;
                return Vec2{a.x + (ndc->x + 1.f) * 0.5f * a.w, a.y + (1.f - ndc->y) * 0.5f * a.h};
            });
            f.dc->PopAxisAlignedClip();
        }
        return true;
    }

    // シーンを 1 フレームに 1 回集める: 物・光・環境光・カメラ (どの画面も同じもの)。骨のあるモデルの姿勢もここで 1 回。
    void Build(const game_production::GameDrawFrame& f) {
        const std::string transform = reflect::TypeOf<space3d::Transform>().name, mesh = reflect::TypeOf<MeshRenderer>().name,
                          camera = reflect::TypeOf<Camera>().name, light = reflect::TypeOf<Light>().name,
                          probe = reflect::TypeOf<ReflectionProbe>().name;
        boxes_.clear();
        meshes_.clear();
        owners_.clear();
        usedStores_ = 0;
        lights_.clear();
        probes_.clear();
        probeFiles_.clear();
        cameras_.clear();
        std::optional<space3d::Ambient> amb;
        std::unordered_map<int, space3d::Mat4> world;  // 親は TreeOrder で子より先に来る
        shown_.clear();                                 // オンのものの位置 (WorldDrawFrame::world)
        std::erase_if(made_, [](const auto& m) { return m.second.from.expired(); });  // (捨てられたかけらの形)
        drawnWith_.clear();                             // ... と、それらを描くモデル (WorldDrawFrame::model)
        for (const auto& t : f.scene.TreeOrder()) {
            const auto& e = *t.entity;
            TakeAmbient(t, amb);  // (位置は要らない: エディターのビューと同じ決め方)
            const auto it = world.find(e.data.parent);
            const space3d::Mat4 parent = it != world.end() ? it->second : space3d::Mat4{};
            const game_production::Component* tc = e.FindComponent(transform);
            if (!tc || !tc->Known()) {
                world[e.data.id] = parent;
                continue;
            }
            const space3d::Mat4 w = space3d::WorldMatrix(parent, *static_cast<const space3d::Transform*>(tc->value.Get()));
            world[e.data.id] = w;
            if (!t.activeInHierarchy) continue;  // オフ: ゲームには出ない
            shown_[e.data.id] = w;
            const game_production::Component* cc = e.FindComponent(camera);
            const game_production::Component* lc = e.FindComponent(light);
            const game_production::Component* mc = e.FindComponent(mesh);
            if (cc && cc->Known()) {
                const Camera& cam = *static_cast<const Camera*>(cc->value.Get());
                cameras_.try_emplace(e.data.id, cam, SeenFrom(cam, w));  // (揺れ: 映すときだけ)
            }
            if (lc && lc->Known() && LightShown(*static_cast<const Light*>(lc->value.Get()))) {
                lights_.push_back(ToRenderLight(*static_cast<const Light*>(lc->value.Get()), w));
            }
            if (const game_production::Component* pc = e.FindComponent(probe); pc && pc->Known()) {
                const ReflectionProbe& rp = *static_cast<const ReflectionProbe*>(pc->value.Get());
                probes_.push_back(ToProbeDraw(rp, w, e.data.id));
                probeFiles_.push_back(rp.bake == ProbeBake::File ? rp.file : AssetRef{});
            }
            if (!mc || !mc->Known()) continue;  // メッシュ が無い: 見えるものが無い (空のエンティティ、カメラ、パーティクル ...)
            const MeshRenderer* mr = static_cast<const MeshRenderer*>(mc->value.Get());
            if (!MeshShown(*mr)) continue;  // 色の透明度 0: 描かない (影も)
            const bool shadow = mr->castShadows;
            constexpr Color kPlain = kPlainShapeColor;  // 箱 (モデルが無い) と単純な形 (エディターのゲームビューと同じ)
            // マテリアルの欄 (MeshRenderer::materials): 形は 0 番、モデルは i 番が自身の i 番の代わり。
            slots_.clear();
            for (const AssetRef& ref : mr->materials) slots_.push_back(MaterialOf(f, ref));
            // Play の中でその場で作った形 (斬ったかけら: MadeMeshes.h)。無くなっていれば、いつもの形やモデルで。
            if (const MadeModel* made = mr->made != 0 ? MadeOf(f, mr->made) : nullptr) {
                meshes_.push_back({made->gpu.get(), w, mr->color, shadow, MeshMaterials(false, made->materials, slots_, Store())});
                meshes_.back().motionId = MotionIdOf(e.data.id);
                owners_.push_back({e.data.id, nullptr});
                drawnWith_[e.data.id] = made->gpu.get();
                continue;
            }
            if (const auto shape = ShapeOf(mr->shape)) {
                if (const space3d::GpuMesh* g = renderer_.ShapeOf(*shape, ArchOf(*mr))) {
                    const auto mats = MeshMaterials(true, {}, slots_, Store());
                    meshes_.push_back({g, w, Tinted(mats.empty() ? kPlain : Color{1, 1, 1, 1}, mr->color), shadow, mats});
                    meshes_.back().motionId = MotionIdOf(e.data.id);
                    owners_.push_back({e.data.id, nullptr});
                    drawnWith_[e.data.id] = g;
                }
                continue;
            }
            if (const Model* model = ModelOf(f, mr->model)) {
                meshes_.push_back({model->gpu.get(), w, mr->color, shadow, MeshMaterials(false, model->materials, slots_, Store())});
                meshes_.back().motionId = MotionIdOf(e.data.id);
                meshes_.back().lod = LodOf(*mr);  // (自動の LOD: 部品の「LOD を使う」「段を固定」)
                owners_.push_back({e.data.id, model->skinned.skin ? &model->skinned : nullptr});
                drawnWith_[e.data.id] = model->gpu.get();
                continue;
            }
            boxes_.push_back({w, Tinted(kPlain, mr->color), shadow, false, MotionIdOf(e.data.id)});
        }
        // (kMaxLights より多いとき: レンダラーの MakeLights が選ぶ - 影を付ける太陽は順番で切られない。)
        ambient_ = amb.value_or(space3d::Ambient{});
        // 骨のあるモデルの姿勢 (アニメーター: MeshPose.h)。誰も答えなければ休みの姿勢。どの画面も同じ姿勢。
        if (!posersMade_) {
            posersMade_ = true;
            posers_ = MakePosers(f.registry);
        }
        MeshPoseFrame pf{f.scene, f.dt, true, {}, seconds_, nullptr, f.registry};
        ApplyPoses(posers_, pf, owners_, meshes_);
    }

    // 裏で読んだシーンのモデルとマテリアルを、描くときと同じ ModelOf / MaterialOf で GPU に上げておく (時間まで)。
    game_production::PrepareCount Prepare(const game_production::GameDrawFrame& f, double until) override {
        game_production::PrepareCount n;
        if (!Start(f)) return n;  // (描けない: 用意する物も無い)
        const std::string mesh = reflect::TypeOf<MeshRenderer>().name;
        std::unordered_set<std::string> seen;
        auto one = [&](const std::string& guid, bool cached, auto&& make) {
            if (guid.empty() || !seen.insert(guid).second) return;
            ++n.total;
            if (cached || game_production::LoadClock() < until) {
                make();
                ++n.done;
            }
        };
        for (const game_production::SceneEntity& e : f.scene.Entities()) {
            const game_production::Component* mc = e.FindComponent(mesh);
            if (!mc || !mc->Known()) continue;
            const MeshRenderer* mr = static_cast<const MeshRenderer*>(mc->value.Get());
            for (const AssetRef& ref : mr->materials) {
                one("m:" + ref.guid, ref.Empty() || materials_.contains(ref.guid), [&] { MaterialOf(f, ref); });
            }
            if (!ShapeOf(mr->shape) && !mr->model.Empty()) one("o:" + mr->model.guid, models_.contains(mr->model.guid), [&] { ModelOf(f, mr->model); });
        }
        return n;
    }

private:
    // 3D の描画を始める (GPU のデバイスが作り直されたら、その上に作ったものを全部捨てて作り直す)。false: 描けない。
    bool Start(const game_production::GameDrawFrame& f) {
        if (renderer_.Ready() && generation_ == f.gfx.Generation()) return true;
        pictures3d_.clear();  // (画面ごとの描き手・絵・空・パーティクル)
        models_.clear();  // (もう無いデバイスの上に作ったもの)
        made_.clear();
        pictures_.clear();
        materials_.clear();
        shaders_.Clear();
        stores_.clear();
        live_.Clear();
        worldMeshSet_.Reset();
        generation_ = f.gfx.Generation();
        std::string err;
        if (!renderer_.Init(f.gfx.D3D(), &err)) {
            if (!told_) log::Error("3D の描画を始められません: {}", err);
            told_ = true;
            return false;
        }
        return true;
    }

    struct Model {
        std::shared_ptr<const space3d::GpuMesh> gpu;
        std::vector<space3d::DrawMaterial> materials;
        SkinnedModel skinned;  // 骨のあるモデル: 骨とクリップ (無ければ skin は null)
    };
    // アセット id が指す焼いたモデルを、最初に GPU に置く (null: 箱を描く - 1 度だけ知らせる)。
    const Model* ModelOf(const game_production::GameDrawFrame& f, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        auto [it, first] = models_.try_emplace(ref.guid);
        if (!first) return it->second.gpu ? &it->second : nullptr;
        std::string err;
        const auto bytes = f.asset(ref);
        std::vector<space3d::TextureSampling> sampling;  // 画像ごと: 読み方 (その取り込みの設定)
        auto mesh = bytes ? space3d::ReadBakedMesh(*bytes, &err, &sampling) : std::nullopt;
        if (!mesh) {
            log::Warn("モデルを読めないので箱で描きます ({}): {}", ref.guid, bytes ? err : std::string("ゲームに入っていません"));
            return nullptr;
        }
        // クリップは別のファイル (.rmclip。使っているものだけが焼いてある)。
        for (const std::string& problem : space3d::LoadClipFiles(*mesh, [&f](std::string_view path) { return f.file(std::string(path)); })) {
            log::Warn("モデル {} の{}", ref.guid, problem);
        }
        Model& m = it->second;
        UseSlotZeroForBareModel(*mesh);  // (材質の無いモデルにも、メッシュの 0 番のマテリアルが入る)
        m.gpu = renderer_.Upload(*mesh, &err);
        if (!m.gpu) {
            log::Warn("モデルを GPU に上げられないので箱で描きます ({}): {}", ref.guid, err);
            return nullptr;
        }
        m.skinned = TakeSkinned(*mesh);  // (骨とクリップ: 姿勢を尋ねるときに渡す)
        if (m.skinned.skin) {
            log::Info("骨のあるモデルです: {} (骨 {} 本・クリップ {} 個)", ref.guid, m.skinned.skin->skeleton.bones.size(), m.skinned.clips->size());
        }
        int pictures = 0;
        for (const space3d::MeshMaterial& mat : mesh->materials) {
            space3d::DrawMaterial d = space3d::MaterialNumbers(mat);
            const auto slots = space3d::PictureSlots(mat);
            for (size_t slot = 0; slot < slots.size(); ++slot) {
                if (slots[slot].image < 0) continue;
                const size_t image = static_cast<size_t>(slots[slot].image);
                if (image >= mesh->images.size()) continue;  // (壊れた .rmmesh: 絵の外を指す番号は絵なしに。ExportBake と同じ)
                if (auto tex = BakedPicture(f, mesh->images[image].file, image < sampling.size() ? sampling[image] : space3d::TextureSampling{}, "モデル")) {
                    space3d::SetPicture(d, slot, std::move(tex));
                    ++pictures;
                }
            }
            m.materials.push_back(std::move(d));
        }
        log::Info("モデルを GPU に上げました: {} (三角形 {}・材質 {}・絵 {})", ref.guid, mesh->indices.size() / 3, mesh->materials.size(), pictures);
        return &m;
    }

    // 焼いた絵 (DDS: 書き出しが作った `path`) を GPU に置く。BC7 の無い GPU では素の RGBA にする。
    // null: 読めない (`what` の絵として理由を知らせる)。
    space3d::TextureRef BakedPicture(const game_production::GameDrawFrame& f, const std::string& path, const space3d::TextureSampling& sampling,
                                     const char* what) {
        std::string err;
        const auto dds = f.file(path);
        auto pixels = dds ? space3d::ReadDds(std::span(reinterpret_cast<const uint8_t*>(dds->data()), dds->size()), &err) : std::nullopt;
        if (!pixels) {
            log::Warn("{}の絵を読めません ({}): {}", what, path, dds ? err : std::string("ゲームに入っていません"));
            return nullptr;
        }
        if (pixels->format == space3d::TextureFormat::BC7 && !renderer_.SupportsBC7()) {
            for (platform::Image& level : pixels->levels) level = space3d::Decompress(level, pixels->format);
            pixels->format = space3d::TextureFormat::Rgba8;
        }
        auto tex = renderer_.UploadTexture(*pixels, &err, sampling);
        if (!tex) log::Warn("{}の絵を GPU に上げられません ({}): {}", what, path, err);
        return tex;
    }

    // アセット id が指す焼いたマテリアル (.rmmat + 焼いた絵) を、最初に GPU に置く。null: 空の欄、
    // 入っていない、読めない (1 度だけ知らせる - その欄は無いものとして描く)。
    const space3d::DrawMaterial* MaterialOf(const game_production::GameDrawFrame& f, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        auto [it, first] = materials_.try_emplace(ref.guid);
        if (!first) return it->second ? &*it->second : nullptr;
        std::string err;
        const auto bytes = f.asset(ref);
        const auto mat = bytes ? ReadMaterial(*bytes, &err) : std::nullopt;
        if (!mat) {
            log::Warn("マテリアルを読めないので、その欄なしで描きます ({}): {}", ref.guid, bytes ? err : std::string("ゲームに入っていません"));
            return nullptr;
        }
        const std::vector<BakedMaterialPicture> baked = ReadBakedPictures(*bytes);
        int pictures = 0;
        it->second = MaterialLook(*mat, [&](const MaterialPicture&, size_t slot) -> space3d::TextureRef {
            if (slot < baked.size() && !baked[slot].live.empty()) {
                // 映す絵: カメラの今の絵 (LivePictures が毎フレーム写す)。
                auto tex = live_.Get(baked[slot].live, renderer_, f.pictures, f.asset);
                pictures += tex ? 1 : 0;
                return tex;
            }
            if (slot >= baked.size() || baked[slot].path.empty()) return nullptr;  // (書き出しが焼けなかった: その絵なし。エディターと同じ)
            auto tex = BakedPicture(f, baked[slot].path, space3d::UnpackSampling(static_cast<uint8_t>(baked[slot].sampling)), "マテリアル");
            pictures += tex ? 1 : 0;
            return tex;
        });
        // 材質のシェーダー (.rmshader): ゲームに入ったファイルをここでコンパイルする (空のシェーダーと同じ)。
        // 絵の欄は、書き出しが焼いた絵 (baked の名前のあるもの)。
        if (!mat->shader.Empty()) {
            MaterialShaders::Sources sources;
            sources.code = [&f](const AssetRef& r) { return f.asset(r); };
            sources.name = [](const AssetRef& r) { return r.guid; };
            sources.readEvery = -1;  // ゲームのファイルは変わらない
            if (const LoadedMaterialShader* s = shaders_.Get(renderer_, mat->shader, sources)) {
                ApplyMaterialShader(*it->second, *mat, *s, [&](const shader::Param& p, const AssetRef&, size_t) -> space3d::TextureRef {
                    const auto b = std::find_if(baked.begin(), baked.end(), [&](const BakedMaterialPicture& x) { return x.name == p.name; });
                    if (b == baked.end() || b->path.empty()) return nullptr;  // (焼けなかった: 0 として読む。エディターと同じ)
                    auto tex = BakedPicture(f, b->path, space3d::UnpackSampling(static_cast<uint8_t>(b->sampling)), "マテリアルのシェーダー");
                    pictures += tex ? 1 : 0;
                    return tex;
                });
                log::Info("マテリアルのシェーダーで描きます: {} (シェーダー {}・数の欄 {}{})", ref.guid, mat->shader.guid, it->second->shader.values.size(),
                          s->source.unlit ? "・光なし" : "");
            }
        }
        log::Info("マテリアルを GPU に上げました: {} (絵 {})", ref.guid, pictures);
        return &*it->second;
    }

    // このフレームでマテリアルを替えた物の材質の置き場 (MeshDraw::materials が指す。フレームの間は動かない)。
    std::vector<space3d::DrawMaterial>& Store() {
        if (usedStores_ == stores_.size()) stores_.emplace_back();
        return stores_[usedStores_++];
    }

    // 空の画像 (画像アセット: 焼いたものそのまま、またはファイル) を GPU に置く。最初に
    // (null: 読めない - 1 度だけ知らせる)。
    space3d::TextureRef PictureOf(const game_production::GameDrawFrame& f, const AssetRef& ref) {
        auto [it, first] = pictures_.try_emplace(ref.guid);
        if (!first) return it->second;
        std::string err;
        const auto bytes = f.asset(ref);
        const auto baked = bytes ? asset::ReadBakedImage(*bytes, &err) : std::nullopt;
        std::optional<platform::Image> image;
        if (baked) {
            const auto* data = reinterpret_cast<const uint8_t*>(baked->picture.data());
            image = platform::DecodeImage(f.gfx.Wic(), std::span(data, baked->picture.size()), platform::PixelOrder::Rgba,
                                          {space3d::kMaxTextureSize, space3d::kMaxTextureSize}, &err);
        }
        if (image) it->second = renderer_.UploadTexture(*image, true, &err);
        if (!it->second) log::Warn("空の画像を読めません ({}): {}", ref.guid, bytes ? err : std::string("ゲームに入っていません"));
        return it->second;
    }

    // 焼いた反射プローブ (.rmprobe) を描き手 `r` の GPU に置く。最初に 1 回 (null: 無い・読めない - 1 度だけ知らせる)。
    space3d::TextureRef BakedProbeOf(const game_production::GameDrawFrame& f, space3d::Renderer& r, const AssetRef& ref) {
        if (ref.Empty()) return nullptr;
        auto [it, first] = bakedProbes_.try_emplace(std::format("{}@{}", ref.guid, r.Id()));
        if (!first) return it->second;
        std::string err;
        const auto bytes = f.asset(ref);
        const auto file = bytes ? space3d::ReadProbeFile(std::span(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size()), &err) : std::nullopt;
        if (file) it->second = r.UploadProbe(*file, &err);
        if (!it->second) log::Warn("焼いた反射プローブを読めません ({}): {}", ref.guid, bytes ? err : std::string("ゲームに入っていません"));
        return it->second;
    }

    space3d::Renderer renderer_;  // モデル・絵を GPU に置くもの (最初の画面もこれで描く)
    std::vector<std::unique_ptr<ViewPicture>> pictures3d_;  // GameDrawFrame::views の番号ごと
    std::unordered_map<std::string, Model> models_;
    // Play の中でその場で作った形 (MadeMeshes.h の番号ごと)。元の形が捨てられたら (from が切れたら) 捨てる。
    struct MadeModel {
        std::weak_ptr<const space3d::MeshData> from;
        std::shared_ptr<const space3d::GpuMesh> gpu;
        std::vector<space3d::DrawMaterial> materials;  // 元のモデルの分は、そのモデルの絵つきのもの
    };
    std::unordered_map<int, MadeModel> made_;
    const MadeModel* MadeOf(const game_production::GameDrawFrame& f, int id) {
        const MadeMesh* src = MadeMeshOf(f.scene, id);
        if (!src || !src->mesh) return nullptr;
        auto [it, first] = made_.try_emplace(id);
        MadeModel& m = it->second;
        if (!first && m.from.lock() == src->mesh) return m.gpu ? &m : nullptr;
        m = {};
        m.from = src->mesh;
        std::string err;
        m.gpu = renderer_.Upload(*src->mesh, &err);
        if (!m.gpu) {
            log::Warn("斬ったかけらの形を GPU に上げられません: {}", err);
            return nullptr;
        }
        const Model* model = src->source.Empty() ? nullptr : ModelOf(f, src->source);
        for (size_t i = 0; i < src->mesh->materials.size(); ++i) {
            const bool own = model && i < model->materials.size() && i < static_cast<size_t>(std::max(src->sourceMaterials, 0));
            m.materials.push_back(own ? model->materials[i] : space3d::MaterialNumbers(src->mesh->materials[i]));
        }
        return &m;
    }
    std::unordered_map<std::string, space3d::TextureRef> pictures_;  // 空の分。アセット id ごと
    std::unordered_map<std::string, std::optional<space3d::DrawMaterial>> materials_;  // .rmmat。アセット id ごと (nullopt: 読めない)
    std::vector<const space3d::DrawMaterial*> slots_;  // 今のエンティティのマテリアルの欄
    std::deque<std::vector<space3d::DrawMaterial>> stores_;  // Store (deque: 足しても前のものは動かない)
    size_t usedStores_ = 0;
    LivePictures live_;  // マテリアルに貼る映す絵
    MaterialShaders shaders_;  // マテリアルの「シェーダー」の欄 (.rmshader)
    double seconds_ = 0;  // 空が動くもとになるゲームの時間
    int renderScale_ = 100;  // 前に描いた細かさ (%。変わったらログに)
    std::vector<space3d::MeshDraw> meshes_;       // エンティティの物 (骨の姿勢つき。owners_ と同じ並び)
    std::vector<space3d::MeshDraw> frameMeshes_;  // ... と、画面ごとの地形 (RenderFrame::meshes)
    WorldMeshSet worldMeshSet_;                   // ほかのプラグインが描くメッシュの描き手 (地形)
    std::vector<space3d::MeshDraw> worldMeshes_;  // ... がこの画面に描くもの
    std::vector<space3d::BundleDraw> worldBundles_;  // ... の草の束
    std::vector<space3d::PatchDraw> worldPatches_;   // ... の CDLOD の地形
    uint64_t generation_ = 0;
    std::vector<space3d::Box> boxes_;
    std::vector<space3d::LineVertex> debugLines_;
    game_production::DebugTextPainter texts_;  // rm::Debug::Text (3D)
    std::vector<space3d::Light> lights_;
    std::vector<space3d::Light> frameLights_;  // ... を画面の空に合わせたもの
    std::vector<space3d::ProbeDraw> probes_;
    std::vector<AssetRef> probeFiles_;              // ... と同じ並び: 「ファイルから」の焼いたファイル (ほか: 空)
    std::vector<space3d::ProbeDraw> frameProbes_;   // ... に焼いた絵を入れた、この画面の分
    std::unordered_map<std::string, space3d::TextureRef> bakedProbes_;  // 焼いたプローブ。"アセット id@描き手" ごと    // 反射プローブ (ReflectionProbe.h)
    space3d::Ambient ambient_;
    std::unordered_map<int, std::pair<Camera, space3d::Mat4>> cameras_;  // オンのカメラとその場所 (エンティティの id)
    bool told_ = false;
    std::unordered_map<int, space3d::Mat4> shown_;
    std::unordered_map<int, const space3d::GpuMesh*> drawnWith_;  // 各エンティティを描くモデル
    // 骨のあるモデルの姿勢を決めるもの (MeshPose.h)。最初のフレームで作る。
    std::vector<std::unique_ptr<MeshPoser>> posers_;
    bool posersMade_ = false;
    std::vector<PoseOwner> owners_;  // meshes_ と同じ並び
};

}  // namespace

std::unique_ptr<game_production::GameDrawer> CreateGameDraw3D() { return std::make_unique<Draw3D>(); }

namespace {

// 書き出したゲームがこのプラグインから登録するもの (生成される main が下の C の名前で呼ぶ):
// エディターも持つランタイム側と、描き手 (エディターにはかわりにシーンビューがある)。
void RegisterForGame(RuntimeRegistry& registry) {
    RegisterRuntime(registry);
    static const game_production::GameDrawInfo kDraw{"3d", 0, &CreateGameDraw3D};
    registry.Contribute(game_production::kGameDrawPoint, kDraw);
}

}  // namespace

}  // namespace rm::game_x_3d

RM_RUNTIME_ENTRY(rm_engine, game_x_3d, rm::game_x_3d::RegisterForGame)
