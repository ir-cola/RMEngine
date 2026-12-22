#include "rm_engine/weather/runtime/WeatherDraw.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "rm_engine/game_x_3d/runtime/Sky.h"
#include "rm_engine/space3d/runtime/RendererShaders.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/weather/runtime/Falling.h"
#include "rm_engine/weather/runtime/Lightning.h"
#include "rm_engine/weather/runtime/RainShafts.h"
#include "rm_engine/weather/runtime/WeatherBlocks.h"
#include "rm_engine/weather/runtime/WeatherPlace.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>

#pragma comment(lib, "d3dcompiler.lib")

namespace rm::weather {

namespace {

template <class T>
using Ptr = Microsoft::WRL::ComPtr<T>;

bool Compile(const std::string& text, const char* entry, const char* target, Ptr<ID3DBlob>& out, std::string& error) {
    Ptr<ID3DBlob> messages;
    const HRESULT hr = D3DCompile(text.data(), text.size(), "weather", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &messages);
    if (SUCCEEDED(hr)) return true;
    error = std::string(entry) + (messages ? std::string(": ") + static_cast<const char*>(messages->GetBufferPointer()) : std::string());
    return false;
}

// 稲妻 (Lightning.h の BoltRibbons の帯): 芯は白く、にじみは淡い青。足すだけ (加算)。
const char kBoltHlsl[] = R"(
cbuffer Bolt : register(b4) {
    float4x4 boltViewProj;
    float4 boltColor;  // rgb: 一番明るい所の色 (明るさを掛けたもの)
};
struct BoltIn {
    float3 pos : POSITION;
    float2 look : TEXCOORD0;  // x: 帯を横切る場所 (-1 .. 1)、y: 明るさの割合
};
struct BoltOut {
    float4 pos : SV_Position;
    float2 look : TEXCOORD0;
};
BoltOut BoltVS(BoltIn i) {
    BoltOut o;
    o.pos = mul(boltViewProj, float4(i.pos, 1));
    o.look = i.look;
    return o;
}
float4 BoltPS(BoltOut i) : SV_Target {
    const float a = exp(-i.look.x * i.look.x * 3.0);
    return float4(boltColor.rgb * (i.look.y * a), 0);
}
)";

struct BoltConstants {
    float viewProj[16];
    float color[4];
};
static_assert(sizeof(BoltConstants) % 16 == 0);
static_assert(sizeof(BoltVertex) == 20, "BoltIn と合わせる");
constexpr UINT kBoltVertices = 4096;  // (幹 128 本 + 枝 4 x 32 本) x 12 より多く

class WeatherDraw final : public game_x_3d::WorldDrawer {
public:
    void PrepareFrame(const game_x_3d::WorldDrawFrame& f, game_x_3d::FrameAdditions& out) override {
        RM_PROFILE("天候: フレームの準備", profile::Category::Draw);
        directions_.clear();
        cloudsOf_ = nullptr;
        snowsOf_ = nullptr;
        falls_.clear();
        solids_.clear();
        movingOnly_.clear();
        upMap_ = -1;
        downMap_ = -1;
        anySnow_ = false;
        mapInfo_ = {};
        previewMoving_ = false;
        const Weather* w = f.scene.Setting<Weather>();
        if (!w || !f.atmosphere) return;
        // 場所ごとの降り方 (WeatherPlace.h) に答える者: 雨も雪も降る量のぶん用意し、粒が自分の場所で決める。
        place_ = nullptr;
        const WeatherPlaceInfo* placeInfo = nullptr;
        scene_ = &f.scene;
        float mostLocal = 0;  // (雨雲: シーンの降水量が 0 でも、その場所だけ降る)
        if (f.registry) {
            for (const auto& c : f.registry->Contributions<WeatherPlaceInfo>(kWeatherPlacePoint)) {
                if (!c.item->grid) continue;
                place_ = c.item->grid;
                placeInfo = c.item;
                cloudsOf_ = c.item->clouds;
                snowsOf_ = c.item->cloudSnows;
                const float m = c.item->mostLocal ? c.item->mostLocal(f.scene) : 0.f;
                mostLocal = std::isfinite(m) ? std::clamp(m, 0.f, 1.f) : 0.f;
            }
        }
        // カメラ (この絵を前に描いたときのもの: 描き手はフレームの前にはカメラを知らない)。Play の前の
        // エディターでは、霧と積もった雪の見本をカメラのいる所で決める (粒と同じ。Play と同じ)。
        // カメラが動いている間は次のフレームも描き直す (止まった所で合わせるため)。
        const Vec3 eye = eyeSeen_ ? lastEye_ : Vec3{0, 0, 0};
        if (place_ && !w->wetCounted) {
            previewMoving_ = eyeSeen_ ? !(eye == eyeUsed_) : framesWithoutEye_++ < 3;
            eyeUsed_ = eye;
        }
        WeatherPlace here;
        const bool asked = placeInfo && HerePlaceOf(*w, f.scene, eye, *placeInfo, here);
        const WeatherNow now = NowOf(*w, true, asked ? &here : nullptr);
        const Vec3 wind{now.windX, 0, now.windZ};
        const float placedAmount = std::min(std::max(PrecipitationNow(*w) * kPlaceMostMore, mostLocal), 1.f);
        // 降るもの (それぞれの向きの向きの地図つき) と、濡れたもの (向きごとの地図)。
        const Color light = LightOf(f.sky);
        shaftLight_ = ShaftLightOf(f.sky);
        shaftRegistry_ = f.registry;
        shaftAssets_ = {};
        shaftAssets_.bytes = f.asset;
        // 霧 (と、どしゃぶり・吹雪のぶん): 色は天候から、空気中の光で決まる。
        if (const float fog = FogOf(now); fog > 0) {
            const Color c = FogColorOf(now, light);
            out.fog = {c.r, c.g, c.b, fog};
        }
        for (const auto kind : {Precipitation::Kind::Rain, Precipitation::Kind::Snow}) {
            Precipitation p;
            p.kind = kind;
            p.amount = kind == Precipitation::Kind::Rain ? RainNow(now) : SnowNow(now);
            if (place_) {
                p.amount = placedAmount;  // (どちらも、多いほうの倍率のぶん: 場所で減らす)
                p.placed = true;
                p.base = PrecipitationNow(*w);
            }
            if (!(p.amount > 0)) continue;
            p.seconds = static_cast<float>(f.seconds);
            p.light = light;
            p.windX = now.windX;
            p.windZ = now.windZ;
            p.driftX = w->driftX;
            p.driftZ = w->driftZ;
            p.map = MapForWay(directions_, FallDirection(kind, wind));
            falls_.push_back(p);
        }
        wet_ = WetNow(*w);
        // 場所ごとの濡れと積雪の地図 (答える者がいる Play の間): 絵にして、面と積もった雪がその場所の値を読む。
        // (無い: 向きの濡れと積雪がどこでも同じ - シーン全体で 1 つ)
        const WetMap* map = WetMapNow(*w);
        // エディター (Play の前と止めた後): はじめから積もっている雪を、Play の最初のフレームと同じように
        // 見せる (場所ごとのときは、Play と同じくカメラのまわりの地図で。答える者がマスの地面の高さで聞く: 山の上だけ雪。
        // 答える者が cells を持たない: カメラの高さ - PlaceCellsFor)。見本の地図は Play より粗く広い (kPreviewWetMapCell:
        // 遠くに見える丘も、地図の縁の値ではなくその場所の値で)。
        if (!w->wetCounted && w->snowFromStart) {
            RM_PROFILE("天候: はじめから積もった雪の見本", profile::Category::Draw);
            // 見本の地図 (マスごとに地面の高さと気温を聞く: 1 ms ほど) は、カメラが見本のマスをまたいだとき・2 m 上下したとき
            // (地面が無ければカメラの高さで聞く)・天候が変わったとき・地形や気候を直したとき (答える者の印: cellsStamp) に作り直す。
            // 答える者が印を出さないときだけ、ときどき (30 フレームごと)。
            int previewX = 0, previewZ = 0;
            WetMapFirst(eye, previewX, previewZ, kPreviewWetMapCell);
            const int previewY = std::isfinite(eye.y) ? static_cast<int>(std::clamp(std::floor(eye.y / 2.f), -1e6f, 1e6f)) : 0;
            game_production::AssetAccess assets;
            assets.bytes = f.asset;
            const bool placed = place_ && placeInfo;
            const uint64_t stamp = placed && placeInfo->cells && placeInfo->cellsStamp ? placeInfo->cellsStamp(f.scene, f.registry, &assets) : 0;
            const PreviewKey key{placed, previewX, previewY, previewZ, now, PrecipitationNow(*w), SnowMostOf(*w), stamp};
            const bool again = !(previewKey_ && SamePreview(*previewKey_, key)) || (placed && stamp == 0 && ++previewAge_ >= 30);
            if (again) {
                previewKey_ = key;
                previewAge_ = 0;
                previewWays_.clear();
                previewMap_ = {};
                previewMap_.cell = kPreviewWetMapCell;
                if (place_ && placeInfo) {
                    Weather ask;  // (地図のマスを聞くだけ: placeCells / placeFirstX / Z に書く)
                    if (placeInfo->cells) {
                        placeInfo->cells(ask, f.scene, f.registry, &assets, eye, kPreviewWetMapCell);
                    } else {
                        PlaceCellsFor(ask, f.scene, eye, *placeInfo, kPreviewWetMapCell);
                    }
                    const int firstX = ask.placeFirstX, firstZ = ask.placeFirstZ;
                    previewPlaces_ = std::move(ask.placeCells);
                    MoveWetMap(previewMap_, previewWays_, firstX, firstZ);
                    StartSnowMap(previewMap_, previewWays_, previewPlaces_, now, PrecipitationNow(*w), SnowMostOf(*w));
                } else {
                    StartSnow(previewWays_, now, SnowMostOf(*w));
                }
            }
            if (key.place && !previewWays_.empty()) map = &previewMap_;
            wet_ = previewWays_;
        } else {
            previewKey_.reset();
        }
        if (wet_.size() > kWetWays) wet_.resize(kWetWays);
        mapInfo_ = map && !wet_.empty() && UploadWetMap(f.gfx, *map) ? WetMapInfoOf(*map) : WetMapInfo{};
        wetMaps_.clear();
        for (const WetWay& way : wet_) wetMaps_.push_back(MapForWay(directions_, way.way));  // (同じ向きは 1 枚: 降る雪と積もる雪)
        // 積雪は、各向きの地図が見ている所に積もる。足跡 (ゲームが動いている間だけ): 動く形を
        // 下から見たもの (それだけの専用の地図)。
        // (0.1 mm まで: 溶けて小さくなった最後の塊まで描く)
        for (const WetWay& way : wet_) anySnow_ = anySnow_ || way.snow > 0.0001f;
        if (mapInfo_.cells > 0) anySnow_ = WetMapMostSnow(*map) > 0.0001f;  // (どこかの場所に)
        // 雪片が落ちる高さ: 積もった雪の上 (場所ごとのときは、雪片の出るカメラのまわりで一番深い所。
        // 地図全体の一番深い所にすると、浅い所で雪片が宙に止まる)。
        float lying = 0;
        if (mapInfo_.cells > 0) {
            lying = WetMapMostSnowNear(*map, eye.x, eye.z, kSnowBox);
        } else {
            for (const WetWay& way : wet_) lying += std::isfinite(way.snow) ? std::max(way.snow, 0.f) : 0.f;
        }
        for (Precipitation& p : falls_) p.lying = p.kind == Precipitation::Kind::Snow ? lying : 0.f;
        if (!f.playing) {
            trailsOn_ = false;
        } else if (!trailsOn_) {
            trailsOn_ = true;
            ++trailCount_;  // (新しい Play: まだ足跡なし)
        }
        trailFill_ = trailsOn_ ? SnowFallRate(now) * std::max(f.dt, 0.f) : 0.f;
        if (anySnow_) downMap_ = MapForWay(directions_, {0, -1, 0});  // (雪が積もる先: 上の面、真下に向けて)
        if (anySnow_ && trailsOn_) {  // (動く形だけを見る地図: ほかとまとめない)
            upMap_ = static_cast<int>(directions_.size());
            directions_.push_back({0, 1, 0});
        }
        movingOnly_.assign(directions_.size(), 0);
        if (upMap_ >= 0) movingOnly_[static_cast<size_t>(upMap_)] = 1;
        if (directions_.empty()) return;
        // それらが当たるもの: 見えているメッシュ (2026-11-25 から。前はコライダー)。どれが動くか (足跡) は
        // コネクター 天候 × 物理 が言う。
        RM_PROFILE("天候: 当たる形を集める", profile::Category::Draw);
        if (f.registry) {
            MakeWeatherBlocks(f.scene, *f.registry, f.world, f.model, shapes_, movers_);
        } else {
            WeatherBlocksOf(f.scene, {}, f.world, f.model, shapes_);
        }
        // エンティティでないメッシュ (地形の区画) にも当たり、積もる。
        for (const space3d::MeshDraw& m : f.worldMeshes) {
            if (m.mesh) shapes_.push_back({m.mesh, m.world, m.moving});
        }
        if (shapes_.empty()) {
            for (Precipitation& p : falls_) p.map = -1;  // (当たるものなし: 地図なし - すべて開いている)
            std::fill(wetMaps_.begin(), wetMaps_.end(), -1);
            upMap_ = -1;
            downMap_ = -1;
        } else {
            out.mapDirections = directions_;
            out.mapShapes = shapes_;
            out.mapMovingOnly = movingOnly_;
            // 面の雪が届く割合は、3D 空間が地図を描いたときに焼く (SnowReach。雪の無い時は WetOpen だけ: 焼かない)
            uint32_t snowMaps = 0;
            for (const int m : wetMaps_) {
                if (m >= 0 && m < 32) snowMaps |= 1u << m;
            }
            out.mapReach = {kWetReach, kWetSoft, anySnow_ && snowMaps != 0, snowMaps};
        }
        if (!wet_.empty()) {
            // 濡れた所は地面が覚える (物を動かしても急に変わらない): Play の濡れの間。
            keepRates_.assign(directions_.size(), {});
            uint32_t wetBits = 0;
            WeatherNow raining = now;
            if (place_ && !(raining.rain > 0) && !(raining.snow > 0)) raining.rain = placedAmount;  // (カメラの所では降っていない: よその雨の速さで)
            for (size_t k = 0; k < wet_.size() && k < wetMaps_.size(); ++k) {
                const int m = wetMaps_[k];
                if (m < 0 || m >= 32 || static_cast<size_t>(m) >= keepRates_.size()) continue;
                const WetKeep keep = WetKeepOf(wet_[k], raining);
                keepRates_[static_cast<size_t>(m)] = {keep.rise, keep.fall, keep.swell};
                wetBits |= 1u << m;
            }
            out.mapMemory = {w->wetCounted && wetBits != 0, wetBits, trailCount_, f.playing ? std::max(f.dt, 0.f) : 0.f, keepRates_};
            surface_.code = WetSurfaceHlsl();
            surface_.data = WetSurfaceData(wet_, wetMaps_, mapInfo_);
            surface_.texture = mapInfo_.cells > 0 ? wetMapSrv_.Get() : nullptr;
            out.surface = &surface_;
        }
        // 高さのある積もった雪 (向きの地図が見ている所に。薄いうちはまだらに) と、その足跡。
        if (anySnow_ && downMap_ >= 0 && LayerReady(f.gfx)) {
            solids_.push_back([this](const space3d::ExtraDrawContext& dc) { DrawSnow(dc); });
            out.solids = solids_;
        }
    }

    void Prepare(const game_x_3d::WorldDrawFrame& f, std::vector<space3d::ExtraDraw>& out) override {
        // 雷の稲妻 (2026-11-26): ゲームが動いている間、雷が光ることのある天気なら (光っていなくても次のフレームを描く)。
        const Weather* w = f.scene.Setting<Weather>();
        const bool storm = w && f.atmosphere && f.playing && LightningOn(*w);
        animating_ = (!falls_.empty() && f.playing) || storm || previewMoving_;
        // カメラを覚える (次の PrepareFrame が、カメラのいる所の降り方と積もった雪の見本に使う)。
        if (w && f.atmosphere && place_) {
            out.push_back([this](const space3d::ExtraDrawContext& dc) {
                lastEye_ = dc.eye;
                eyeSeen_ = true;
            });
        }
        if (storm) {
            if (const auto strike = StrikeAt(f.seconds); strike && BoltReady(f.gfx)) {
                out.push_back([this, s = *strike](const space3d::ExtraDrawContext& dc) { DrawBolt(dc, s); });
            }
        }
        // 遠くの雨の幕 (描いた雨雲の下: 雨粒の見えない所)。粒より先 (遠くにある)。
        if (cloudsOf_ && scene_ && w && f.atmosphere && ShaftReady(f.gfx)) {
            const WeatherNow now = NowOf(*w);
            out.push_back([this, seconds = f.seconds, wind = Vec2{now.windX, now.windZ}](const space3d::ExtraDrawContext& dc) { DrawShafts(dc, seconds, wind); });
        }
        if (falls_.empty() || !Ready(f.gfx)) return;
        for (const Precipitation& p : falls_) {
            out.push_back([this, p](const space3d::ExtraDrawContext& dc) { DrawFall(dc, p); });
        }
    }

    bool Animating() const override { return animating_; }

private:
    // 粒を照らすもの: 空と太陽 / 月 (と雷の光) - 下の地面と同じくらい。空がなければ鈍い灰色。
    static Color LightOf(const game_x_3d::SkyLook* sky) {
        if (!sky) return {0.6f, 0.6f, 0.65f, 1};
        const float s = sky->lightStrength * 0.9f, f = sky->flash;
        return {sky->ambientSky.r * 2 + sky->lightColor.r * s + f, sky->ambientSky.g * 2 + sky->lightColor.g * s + f,
                sky->ambientSky.b * 2 + sky->lightColor.b * s + f, 1};
    }

    // 遠くの雨の幕を照らすもの: 雨雲の下 (雲の影) の光。空全体からの光と、雲を抜けた少しの太陽 / 月 (と雷の光)。
    // 色みを少し抜く (雨雲の下は灰色)。日なたの光 (LightOf) で照らすと、晴れた日に白っぽく明るい帯に見えた。
    static Color ShaftLightOf(const game_x_3d::SkyLook* sky) {
        if (!sky) return {0.42f, 0.42f, 0.46f, 1};
        const float s = sky->lightStrength * 0.2f, f = sky->flash;
        const float r = sky->ambientSky.r * 2 + sky->lightColor.r * s + f, g = sky->ambientSky.g * 2 + sky->lightColor.g * s + f,
                    b = sky->ambientSky.b * 2 + sky->lightColor.b * s + f;
        const float grey = r * 0.3f + g * 0.59f + b * 0.11f;
        constexpr float k = 0.35f;
        return {r + (grey - r) * k, g + (grey - g) * k, b + (grey - b) * k, 1};
    }

    // 絵のデバイスの上のシェーダーと定数バッファ (新しいデバイスのたびに作り直す)。
    bool Ready(platform::Gfx& gfx) {
        if (generation_ == gfx.Generation() && (vs_ || failed_)) return vs_ != nullptr;
        generation_ = gfx.Generation();
        vs_.Reset();
        ps_.Reset();
        cb_.Reset();
        quadIndices_.Reset();
        blend_.Reset();
        raster_.Reset();
        failed_ = false;
        ID3D11Device* device = gfx.D3D();
        if (!device) return false;
        const std::string text = std::string(space3d::kColorHlsl) + space3d::kDirectionMapHlsl + kFallHlsl;
        Ptr<ID3DBlob> vs, ps;
        std::string error;
        D3D11_BUFFER_DESC cd{};
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.ByteWidth = sizeof(FallConstants);
        cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        // 粒の角の番号の並び (FallQuadIndices): いちばん多いときの分を 1 度だけ。
        const std::vector<uint32_t> quads = FallQuadIndices(kMostFallQuads);
        D3D11_BUFFER_DESC qd{};
        qd.Usage = D3D11_USAGE_IMMUTABLE;
        qd.ByteWidth = static_cast<UINT>(quads.size() * sizeof(uint32_t));
        qd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA qdata{quads.data(), 0, 0};
        // 専用のステート (ExtraDraw は前の描画が残したものを受け取る: 光る粒は加算になる)。
        D3D11_BLEND_DESC bl{};
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.MultisampleEnable = TRUE;
        if (!Compile(text, "FallVS", "vs_4_0", vs, error) || !Compile(text, "FallPS", "ps_4_0", ps, error) ||
            FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_)) ||
            FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_)) ||
            FAILED(device->CreateBuffer(&cd, nullptr, &cb_)) || FAILED(device->CreateBuffer(&qd, &qdata, &quadIndices_)) ||
            FAILED(device->CreateBlendState(&bl, &blend_)) ||
            FAILED(device->CreateRasterizerState(&rd, &raster_))) {
            log::Error("雨・雪を描く準備ができません: {}", error);
            vs_.Reset();
            failed_ = true;
            return false;
        }
        return true;
    }

    // 積もった雪のシェーダー (レンダラーの文から作る: モデルと同じように照らす)、その格子の
    // 頂点、足跡の 2 枚の絵 - デバイスごとに 1 回。
    bool LayerReady(platform::Gfx& gfx) {
        if (layerGeneration_ == gfx.Generation() && (layerVs_ || layerFailed_)) return layerVs_ != nullptr;
        layerGeneration_ = gfx.Generation();
        layerVs_.Reset();
        layerPs_.Reset();
        layerCb_.Reset();
        layerIndices_.Reset();
        baked_ = {};
        trailVs_.Reset();
        trailPs_.Reset();
        trailCb_.Reset();
        for (TrailPicture& t : trails_) t = {};
        layerFailed_ = false;
        ID3D11Device* device = gfx.D3D();
        if (!device) return false;
        const std::string base = space3d::RendererShaderText(WetSurfaceHlsl());
        const bool bakes = device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0 && MakeBaked(device, base);
        const std::string layerText = base + SnowLayerHlsl(false), trailText = base + kSnowTrailHlsl;
        Ptr<ID3DBlob> vs, ps, tvs, tps;
        std::string error;
        auto cbuffer = [&](UINT bytes, Ptr<ID3D11Buffer>& out) {
            D3D11_BUFFER_DESC cd{};
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.ByteWidth = bytes;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            return SUCCEEDED(device->CreateBuffer(&cd, nullptr, &out));
        };
        // 1 マスにつき三角形 4 つの格子 (頂点は行ごとに番号を振る: SnowLayerVS): 対角線 "/" で分けた 2 つと、"\" で分けた 2 つ。
        // SnowLayerPS がマスごとにどちらか一方だけを残す (段に沿う対角線: 物の根元がのこぎりの歯にならない - ROADMAP 13)。
        // (雪の面を取っておける機械では要らない: MakeBaked)
        bool ok = Compile(trailText, "SnowTrailVS", "vs_4_0", tvs, error) && Compile(trailText, "SnowTrailPS", "ps_4_0", tps, error);
        if (ok && !bakes) {
            const std::vector<uint32_t> indices = SnowLayerIndices(kSnowCells);
            D3D11_BUFFER_DESC id{};
            id.Usage = D3D11_USAGE_IMMUTABLE;
            id.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
            id.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA idata{indices.data(), 0, 0};
            ok = Compile(layerText, "SnowLayerVS", "vs_4_0", vs, error) && Compile(layerText, "SnowLayerPS", "ps_4_0", ps, error) &&
                 SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &layerVs_)) &&
                 SUCCEEDED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &layerPs_)) &&
                 SUCCEEDED(device->CreateBuffer(&id, &idata, &layerIndices_));
        }
        ok = ok && SUCCEEDED(device->CreateVertexShader(tvs->GetBufferPointer(), tvs->GetBufferSize(), nullptr, &trailVs_)) &&
             SUCCEEDED(device->CreatePixelShader(tps->GetBufferPointer(), tps->GetBufferSize(), nullptr, &trailPs_)) &&
             cbuffer(sizeof(SnowLayerConstants), layerCb_) && cbuffer(sizeof(SnowTrailConstants), trailCb_);
        // 足跡: 2 枚の絵。フレームごとに、一方からもう一方へ描く。
        for (TrailPicture& t : trails_) {
            if (!ok) break;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = td.Height = kTrailCells;
            td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            ok = SUCCEEDED(device->CreateTexture2D(&td, nullptr, &t.texture)) && SUCCEEDED(device->CreateShaderResourceView(t.texture.Get(), nullptr, &t.srv)) &&
                 SUCCEEDED(device->CreateRenderTargetView(t.texture.Get(), nullptr, &t.rtv));
        }
        trailsCleared_ = false;
        if (!ok) {
            log::Error("積もった雪を描く準備ができません: {}", error);
            layerVs_.Reset();
            layerFailed_ = true;
            return false;
        }
        return true;
    }

    // 雪の面を取っておくための Compute Shader とバッファ (Falling.cpp の SNOW_BAKED)。できれば layerVs_ / layerPs_ は読むだけの
    // シェーダーになる。できなければ false (描くたびに計算する)。
    bool MakeBaked(ID3D11Device* device, const std::string& base) {
        BakedSnow b;
        const std::string text = base + SnowLayerHlsl(true);
        std::string error;
        const auto cs = [&](const char* entry, Ptr<ID3D11ComputeShader>& out) {
            Ptr<ID3DBlob> code;
            return Compile(text, entry, "cs_5_0", code, error) && SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
        };
        // (`stride` 0: 生のバッファ)
        const auto buffer = [&](UINT count, UINT stride, UINT bind, UINT misc, Ptr<ID3D11Buffer>& out, Ptr<ID3D11UnorderedAccessView>& uav, Ptr<ID3D11ShaderResourceView>* srv) {
            D3D11_BUFFER_DESC d{};
            d.Usage = D3D11_USAGE_DEFAULT;
            d.ByteWidth = count * (stride ? stride : 4);
            d.BindFlags = bind | D3D11_BIND_UNORDERED_ACCESS;
            d.MiscFlags = misc | (stride ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS);
            d.StructureByteStride = stride;
            D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
            u.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            u.Format = stride ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R32_TYPELESS;
            u.Buffer.NumElements = count;
            u.Buffer.Flags = stride ? 0 : D3D11_BUFFER_UAV_FLAG_RAW;
            return SUCCEEDED(device->CreateBuffer(&d, nullptr, &out)) && SUCCEEDED(device->CreateUnorderedAccessView(out.Get(), &u, &uav)) &&
                   (!srv || SUCCEEDED(device->CreateShaderResourceView(out.Get(), nullptr, srv->GetAddressOf())));
        };
        constexpr UINT side = kSnowCells + 1, wide = side + 2 * kSnowBorder;
        Ptr<ID3DBlob> vs, ps;
        const bool ok = cs("SnowCornersCS", b.cornersCs) && cs("SnowPointsCS", b.pointsCs) && cs("SnowTrianglesCS", b.trianglesCs) &&
                        Compile(text, "SnowMeshVS", "vs_5_0", vs, error) && Compile(text, "SnowMeshPS", "ps_5_0", ps, error) &&
                        buffer(wide * wide, 16, D3D11_BIND_SHADER_RESOURCE, 0, b.corners, b.cornersUav, &b.cornersSrv) &&
                        buffer(side * side, kSnowPointBytes, D3D11_BIND_SHADER_RESOURCE, 0, b.points, b.pointsUav, &b.pointsSrv) &&
                        buffer(kSnowCells * kSnowCells * 6, 0, D3D11_BIND_INDEX_BUFFER, 0, b.indices, b.indicesUav, nullptr) &&
                        buffer(5, 0, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, b.args, b.argsUav, nullptr) &&
                        SUCCEEDED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &layerVs_)) &&
                        SUCCEEDED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &layerPs_));
        if (!ok) {
            log::Warn("積もった雪の面を取っておけないので、描くたびに計算します: {}", error);
            layerVs_.Reset();
            layerPs_.Reset();
            return false;
        }
        baked_ = std::move(b);
        return true;
    }

    // 雪の面を計算する (変わったときだけ): 地図・雪の深さ・格子の場所が変わったら全部、足跡のある間は点と三角形だけ毎回。
    // 足跡と地図は、呼ぶ側と同じ物を読む。
    void BakeSnow(const space3d::ExtraDrawContext& dc, const SnowLayerConstants& lk) {
        ID3D11DeviceContext* ctx = dc.ctx;
        std::vector<uint64_t> stamps;  // (雪の面が読む地図だけ: 足跡用の動く形の地図は毎フレーム変わる)
        bool known = true;
        const auto add = [&](int map) {
            if (map < 0) return;
            const uint64_t s = static_cast<size_t>(map) < dc.directionMapStamps.size() ? dc.directionMapStamps[static_cast<size_t>(map)] : 0;
            known = known && s != 0;
            stamps.push_back(s);
        };
        add(downMap_);
        for (const int m : wetMaps_) add(m);
        if (mapInfo_.cells > 0) stamps.push_back(wetMapSerial_);
        const bool same = known && baked_.made && SameSnow(baked_.key, lk) && baked_.stamps == stamps;
        if (same && !trailsOn_) return;
        baked_.key = lk;
        baked_.stamps = std::move(stamps);
        baked_.made = true;
        ID3D11Buffer* cbs[] = {layerCb_.Get(), dc.directionMapsCb};
        ctx->CSSetConstantBuffers(4, 1, &cbs[0]);
        ctx->CSSetConstantBuffers(6, 1, &cbs[1]);
        ID3D11ShaderResourceView* reads[] = {dc.directionMaps, trails_[trailNow_].srv.Get(), mapInfo_.cells > 0 ? wetMapSrv_.Get() : nullptr, nullptr, nullptr};  // t8 .. t12
        ctx->CSSetShaderResources(8, 5, reads);
        ID3D11UnorderedAccessView* writes[4] = {};  // u0 .. u3
        const UINT args[5] = {0, 1, 0, 0, 0};
        constexpr UINT side = kSnowCells + 1, wide = side + 2 * kSnowBorder;
        if (!same) {
            writes[0] = baked_.cornersUav.Get();
            ctx->CSSetUnorderedAccessViews(0, 4, writes, nullptr);
            ctx->CSSetShader(baked_.cornersCs.Get(), nullptr, 0);
            ctx->Dispatch((wide + 7) / 8, (wide + 7) / 8, 1);
        }
        writes[0] = nullptr;
        writes[1] = baked_.pointsUav.Get();
        ctx->CSSetUnorderedAccessViews(0, 4, writes, nullptr);
        ctx->CSSetShaderResources(11, 1, baked_.cornersSrv.GetAddressOf());
        ctx->CSSetShader(baked_.pointsCs.Get(), nullptr, 0);
        ctx->Dispatch((side + 7) / 8, (side + 7) / 8, 1);
        ctx->UpdateSubresource(baked_.args.Get(), 0, nullptr, args, 0, 0);
        writes[1] = nullptr;
        writes[2] = baked_.indicesUav.Get();
        writes[3] = baked_.argsUav.Get();
        ctx->CSSetUnorderedAccessViews(0, 4, writes, nullptr);
        ctx->CSSetShaderResources(12, 1, baked_.pointsSrv.GetAddressOf());
        ctx->CSSetShader(baked_.trianglesCs.Get(), nullptr, 0);
        ctx->Dispatch((kSnowCells + 7) / 8, (kSnowCells + 7) / 8, 1);
        writes[2] = writes[3] = nullptr;
        ID3D11ShaderResourceView* noReads[5] = {};
        ID3D11Buffer* none = nullptr;
        ctx->CSSetUnorderedAccessViews(0, 4, writes, nullptr);
        ctx->CSSetShaderResources(8, 5, noReads);
        ctx->CSSetConstantBuffers(4, 1, &none);
        ctx->CSSetConstantBuffers(6, 1, &none);
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    // 場所ごとの濡れと積雪の地図の絵 (WetMapTexels: デバイスごとに 1 回作り、中身が変わったときだけ送る)。
    bool UploadWetMap(platform::Gfx& gfx, const WetMap& map) {
        if (mapGeneration_ != gfx.Generation()) {
            mapGeneration_ = gfx.Generation();
            wetMapTexture_.Reset();
            wetMapSrv_.Reset();
            mapFailed_ = false;
            wetMapSent_.clear();
            ID3D11Device* device = gfx.D3D();
            if (!device) return false;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = static_cast<UINT>(3 * kWetMapCells);
            td.Height = static_cast<UINT>(kWetMapCells);
            td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&td, nullptr, &wetMapTexture_)) ||
                FAILED(device->CreateShaderResourceView(wetMapTexture_.Get(), nullptr, &wetMapSrv_))) {
                log::Error("場所ごとの濡れと積雪の地図を作れません (シーン全体で 1 つの濡れと積雪で描きます)");
                wetMapTexture_.Reset();
                wetMapSrv_.Reset();
                mapFailed_ = true;
            }
        }
        ID3D11DeviceContext* ctx = gfx.D3DContext();
        if (mapFailed_ || !wetMapTexture_ || !ctx) return false;
        std::vector<float> texels = WetMapTexels(map);
        if (texels.empty()) return false;
        // 前に送った物と同じなら送らない (降り方が変わらない間・見本の雪。192 KB)。
        if (texels.size() == wetMapSent_.size() && std::memcmp(texels.data(), wetMapSent_.data(), texels.size() * sizeof(float)) == 0) return true;
        ctx->UpdateSubresource(wetMapTexture_.Get(), 0, nullptr, texels.data(), static_cast<UINT>(3 * kWetMapCells * 4 * sizeof(float)), 0);
        wetMapSent_ = std::move(texels);
        ++wetMapSerial_;
        return true;
    }

    // 積雪 (RenderFrame::solids: モデルのあと、深度を書き、モデルと同じように照らす): まず足跡が
    // 1 フレーム進み (ゲームが動いている間)、そのあと雪のある向きごとに 1 層。
    void DrawSnow(const space3d::ExtraDrawContext& dc) {
        if (!layerVs_ || !dc.directionMaps) return;
        ID3D11DeviceContext* ctx = dc.ctx;
        ID3D11Buffer* none = nullptr;
        ID3D11ShaderResourceView* noTexture = nullptr;
        ID3D11Buffer* maps = dc.directionMapsCb;
        ID3D11ShaderResourceView* mapTexture = dc.directionMaps;
        if (!trailsCleared_) {  // (新しい絵は何かを持っている: 言っていることに合うワールドのマスはない)
            const float nothing[4] = {1e30f, 1e30f, 1e30f, -1};
            for (TrailPicture& t : trails_) ctx->ClearRenderTargetView(t.rtv.Get(), nothing);
            trailsCleared_ = true;
        }
        if (trailsOn_) {
            TrailPicture& from = trails_[trailNow_];
            TrailPicture& to = trails_[1 - trailNow_];
            const SnowTrailConstants tk = SnowTrailOf(dc.eye, trailCount_, trailFill_, upMap_);
            ctx->UpdateSubresource(trailCb_.Get(), 0, nullptr, &tk, 0, 0);
            // 専用のターゲットとサイズ。絵のものはあとで戻す。
            Ptr<ID3D11RenderTargetView> rtvBefore;
            Ptr<ID3D11DepthStencilView> dsvBefore;
            ctx->OMGetRenderTargets(1, &rtvBefore, &dsvBefore);
            UINT viewports = 1;
            D3D11_VIEWPORT viewportBefore{};
            ctx->RSGetViewports(&viewports, &viewportBefore);
            Ptr<ID3D11BlendState> blendBefore;
            float factorBefore[4] = {};
            UINT maskBefore = 0xFFFFFFFF;
            ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
            ctx->VSSetShaderResources(9, 1, &noTexture);
            ctx->OMSetRenderTargets(1, to.rtv.GetAddressOf(), nullptr);
            const D3D11_VIEWPORT vp{0, 0, static_cast<float>(kTrailCells), static_cast<float>(kTrailCells), 0, 1};
            ctx->RSSetViewports(1, &vp);
            ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
            ID3D11Buffer* cb = trailCb_.Get();
            ID3D11ShaderResourceView* before = from.srv.Get();
            ctx->PSSetConstantBuffers(4, 1, &cb);
            ctx->PSSetShaderResources(9, 1, &before);
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(trailVs_.Get(), nullptr, 0);
            ctx->PSSetShader(trailPs_.Get(), nullptr, 0);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(9, 1, &noTexture);
            ctx->PSSetConstantBuffers(4, 1, &none);
            ctx->OMSetRenderTargets(1, rtvBefore.GetAddressOf(), dsvBefore.Get());
            ctx->RSSetViewports(1, &viewportBefore);
            ctx->OMSetBlendState(blendBefore.Get(), factorBefore, maskBefore);
            trailNow_ = 1 - trailNow_;
        }
        // 層: 雪の面を (変わっていれば) 計算してから描く。取っておけない機械では、頂点シェーダーが地図と足跡を読む。
        // ピクセルシェーダーはモデルのライティングを、そのまま使う。
        ID3D11Buffer* cb = layerCb_.Get();
        const SnowLayerConstants lk = SnowLayerOf(dc.eye, wet_, wetMaps_, downMap_, trailCount_, trailsOn_, mapInfo_);
        ctx->UpdateSubresource(cb, 0, nullptr, &lk, 0, 0);
        const bool bakes = baked_.pointsCs != nullptr;
        if (bakes) BakeSnow(dc, lk);
        ctx->PSSetConstantBuffers(4, 1, &cb);
        ctx->IASetInputLayout(nullptr);  // (頂点は番号から作る)
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(layerVs_.Get(), nullptr, 0);
        ctx->PSSetShader(layerPs_.Get(), nullptr, 0);
        if (bakes) {
            ctx->VSSetShaderResources(12, 1, baked_.pointsSrv.GetAddressOf());
            ctx->IASetIndexBuffer(baked_.indices.Get(), DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexedInstancedIndirect(baked_.args.Get(), 0);
            ctx->VSSetShaderResources(12, 1, &noTexture);
            ctx->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
            ctx->PSSetConstantBuffers(4, 1, &none);
            return;
        }
        ID3D11ShaderResourceView* trail = trails_[trailNow_].srv.Get();
        ctx->VSSetConstantBuffers(4, 1, &cb);
        ctx->VSSetConstantBuffers(6, 1, &maps);
        ctx->VSSetShaderResources(8, 1, &mapTexture);
        ctx->VSSetShaderResources(9, 1, &trail);
        ID3D11ShaderResourceView* place = mapInfo_.cells > 0 ? wetMapSrv_.Get() : nullptr;
        ctx->VSSetShaderResources(10, 1, &place);  // (場所ごとの雪の深さ)
        ctx->IASetIndexBuffer(layerIndices_.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(kSnowCells * kSnowCells * kSnowLayerIndicesPerCell, 0, 0);
        ctx->VSSetConstantBuffers(4, 1, &none);
        ctx->PSSetConstantBuffers(4, 1, &none);
        ctx->VSSetConstantBuffers(6, 1, &none);
        ctx->VSSetShaderResources(8, 1, &noTexture);
        ctx->VSSetShaderResources(9, 1, &noTexture);
        ctx->VSSetShaderResources(10, 1, &noTexture);
    }

    // 目のまわりの雨や雪: 透けて、深度テストをし、深度は書かない (ExtraDraw の描き方と同じ)。
    // 頂点シェーダーで、その向きの向きの地図を読む: どこで当たるか。
    void DrawFall(const space3d::ExtraDrawContext& dc, const Precipitation& p) {
        const uint32_t count = std::min(PrecipitationCount(p), kMostFallQuads);
        if (count == 0 || !vs_) return;
        const bool snow = p.kind == Precipitation::Kind::Snow;
        const FallSpeed speed = FallOf(p.kind);
        FallConstants k{};
        const space3d::Mat4 viewProj = dc.projection * dc.view;
        std::memcpy(k.viewProj, &viewProj.m[0][0], sizeof(k.viewProj));
        k.eye[0] = dc.eye.x, k.eye[1] = dc.eye.y, k.eye[2] = dc.eye.z;
        k.info[0] = snow ? 1.f : 0.f, k.info[1] = p.seconds, k.info[2] = snow ? kSnowBox : kRainBox;
        k.info[3] = dc.directionMaps ? static_cast<float>(p.map) : -1.f;
        k.light[0] = p.light.r, k.light[1] = p.light.g, k.light[2] = p.light.b;
        // カメラの右と上: ビューの最初の 2 行 (m[column][row])。
        k.right[0] = dc.view.m[0][0], k.right[1] = dc.view.m[1][0], k.right[2] = dc.view.m[2][0];
        k.right[3] = snow ? 0.f : std::clamp(p.amount, 0.f, 1.f);  // (どれだけ強いか: 粒の見た目)
        k.up[0] = dc.view.m[0][1], k.up[1] = dc.view.m[1][1], k.up[2] = dc.view.m[2][1];
        k.wind[0] = p.windX, k.wind[1] = p.windZ, k.wind[2] = p.driftX, k.wind[3] = p.driftZ;
        k.fall[0] = speed.least, k.fall[1] = speed.spread, k.fall[2] = speed.carried;
        k.place[3] = std::isfinite(p.lying) ? std::clamp(p.lying, 0.f, kMostSnowDepth) : 0.f;
        if (p.placed && place_ && scene_) {
            // カメラのまわりの格子で、場所ごとの雪の割合 (と降る量の倍率: 多いほうの倍率から減らす)。
            RM_PROFILE("天候: 粒の場所の格子", profile::Category::Draw);
            const float step = (snow ? kSnowBox : kRainBox) / static_cast<float>(kPlaceGrid - 1);
            WeatherPlace grid[kPlaceGridPoints];
            place_(*scene_, dc.eye, step, kPlaceGrid, grid);
            bool any = false;
            float rainNear = 0;  // カメラのまわりで一番強い雨 (粒の見た目: 用意した量は遠くの雨雲の分まで多い)
            for (int i = 0; i < kPlaceGridPoints; ++i) {
                const float s = std::isfinite(grid[i].snow) ? std::clamp(grid[i].snow, 0.f, 1.f) : 0.f;
                // その場所で降る量 (雨雲を含む) を、用意した量で割ったもの。
                float rainHere = 0, snowHere = 0;
                PlacedShare(p.base, grid[i], rainHere, snowHere);
                rainNear = std::max(rainNear, rainHere);
                const float more = p.amount > 0 ? std::clamp((rainHere + snowHere) / p.amount, 0.f, 1.f) : 0.f;
                // (割合 x 倍率: 粒が出る割合。雨は 1 - 雪)
                k.placeSnow[i] = snow ? s * more : 1 - (1 - s) * more;
                any = any || (snow ? k.placeSnow[i] > 0 : k.placeSnow[i] < 1);
            }
            if (!any) return;  // (この降り方はまわりのどこにも降らない)
            if (!snow) k.right[3] = std::clamp(rainNear, 0.f, 1.f);
            k.place[0] = step, k.place[1] = static_cast<float>(kPlaceGrid), k.place[2] = 1.f;
        }
        ID3D11DeviceContext* ctx = dc.ctx;
        ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &k, 0, 0);
        ID3D11Buffer* cb = cb_.Get();
        ID3D11Buffer* maps = dc.directionMapsCb;
        ID3D11ShaderResourceView* mapTexture = dc.directionMaps;
        ctx->VSSetConstantBuffers(4, 1, &cb);
        ctx->PSSetConstantBuffers(4, 1, &cb);
        ctx->VSSetConstantBuffers(6, 1, &maps);
        ctx->VSSetShaderResources(8, 1, &mapTexture);
        // 専用のブレンドとラスタライザー、あとで戻す (深度: ExtraDraw が受け取るとおり - テストする、書かない)。
        Ptr<ID3D11BlendState> blendBefore;
        Ptr<ID3D11RasterizerState> rasterBefore;
        float factorBefore[4] = {};
        UINT maskBefore = 0xFFFFFFFF;
        ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
        ctx->RSGetState(&rasterBefore);
        const float factor[4] = {};
        ctx->OMSetBlendState(blend_.Get(), factor, 0xFFFFFFFF);
        ctx->RSSetState(raster_.Get());
        ctx->IASetInputLayout(nullptr);  // (頂点は番号から作る)
        ctx->IASetIndexBuffer(quadIndices_.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(), nullptr, 0);
        ctx->PSSetShader(ps_.Get(), nullptr, 0);
        ctx->DrawIndexed(count * 6, 0, 0);
        ctx->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
        ID3D11Buffer* none = nullptr;
        ID3D11ShaderResourceView* noTexture = nullptr;
        ctx->VSSetConstantBuffers(4, 1, &none);
        ctx->PSSetConstantBuffers(4, 1, &none);
        ctx->VSSetConstantBuffers(6, 1, &none);
        ctx->VSSetShaderResources(8, 1, &noTexture);
        ctx->OMSetBlendState(blendBefore.Get(), factorBefore, maskBefore);
        ctx->RSSetState(rasterBefore.Get());
    }

    // 稲妻のシェーダーと頂点 (新しいデバイスのたびに作り直す)。
    bool BoltReady(platform::Gfx& gfx) {
        if (boltGeneration_ == gfx.Generation() && (boltVs_ || boltFailed_)) return boltVs_ != nullptr;
        boltGeneration_ = gfx.Generation();
        boltVs_.Reset();
        boltPs_.Reset();
        boltLayout_.Reset();
        boltCb_.Reset();
        boltVb_.Reset();
        boltBlend_.Reset();
        boltRaster_.Reset();
        boltFailed_ = false;
        boltPlaced_ = false;
        ID3D11Device* device = gfx.D3D();
        if (!device) return false;
        const std::string text = kBoltHlsl;
        Ptr<ID3DBlob> vs, ps;
        std::string error;
        D3D11_BUFFER_DESC cd{};
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.ByteWidth = sizeof(BoltConstants);
        cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_BUFFER_DESC vd{};
        vd.Usage = D3D11_USAGE_DYNAMIC;
        vd.ByteWidth = kBoltVertices * sizeof(BoltVertex);
        vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        // 光は足すだけ (色に加算。アルファはそのまま)。
        D3D11_BLEND_DESC bl{};
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.MultisampleEnable = TRUE;
        const D3D11_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (!Compile(text, "BoltVS", "vs_4_0", vs, error) || !Compile(text, "BoltPS", "ps_4_0", ps, error) ||
            FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &boltVs_)) ||
            FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &boltPs_)) ||
            FAILED(device->CreateInputLayout(layout, 2, vs->GetBufferPointer(), vs->GetBufferSize(), &boltLayout_)) ||
            FAILED(device->CreateBuffer(&cd, nullptr, &boltCb_)) || FAILED(device->CreateBuffer(&vd, nullptr, &boltVb_)) ||
            FAILED(device->CreateBlendState(&bl, &boltBlend_)) || FAILED(device->CreateRasterizerState(&rd, &boltRaster_))) {
            log::Error("稲妻を描く準備ができません: {}", error);
            boltVs_.Reset();
            boltFailed_ = true;
            return false;
        }
        return true;
    }

    // 稲妻 1 つ: 新しい稲妻なら、そのときのカメラのまわりに置いて形を作る (光っている間はそこに留まる)。
    void DrawBolt(const space3d::ExtraDrawContext& dc, const Strike& s) {
        if (!boltVs_) return;
        if (!boltPlaced_ || s.seed != boltSeed_) {
            BoltPlace(s.seed, dc.eye, std::min(0.f, dc.eye.y - 1.f), boltTop_, boltBottom_);
            boltPath_ = BoltPath(s.seed, boltTop_, boltBottom_);
            boltSeed_ = s.seed;
            boltPlaced_ = true;
        }
        const float glow = BoltGlow(s.age) * s.strength;
        if (!(glow > 0) || boltPath_.empty()) return;
        BoltRibbons(boltPath_, dc.eye, 1.4f, 10.f, boltVertices_);
        const UINT count = static_cast<UINT>(std::min<size_t>(boltVertices_.size(), kBoltVertices));
        ID3D11DeviceContext* ctx = dc.ctx;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(boltVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        std::memcpy(mapped.pData, boltVertices_.data(), count * sizeof(BoltVertex));
        ctx->Unmap(boltVb_.Get(), 0);
        BoltConstants k{};
        const space3d::Mat4 viewProj = dc.projection * dc.view;
        std::memcpy(k.viewProj, &viewProj.m[0][0], sizeof(k.viewProj));
        // (芯は白く飛ぶほど明るく、にじみは淡い青)
        k.color[0] = 3.2f * glow, k.color[1] = 3.4f * glow, k.color[2] = 4.f * glow;
        ctx->UpdateSubresource(boltCb_.Get(), 0, nullptr, &k, 0, 0);
        // 前の描画のステートは、描いた後に戻す (深度: ExtraDraw が受け取るとおり - テストする、書かない)。
        Ptr<ID3D11BlendState> blendBefore;
        Ptr<ID3D11RasterizerState> rasterBefore;
        Ptr<ID3D11InputLayout> layoutBefore;
        float factorBefore[4] = {};
        UINT maskBefore = 0xFFFFFFFF;
        ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
        ctx->RSGetState(&rasterBefore);
        ctx->IAGetInputLayout(&layoutBefore);
        const float factor[4] = {};
        ctx->OMSetBlendState(boltBlend_.Get(), factor, 0xFFFFFFFF);
        ctx->RSSetState(boltRaster_.Get());
        ID3D11Buffer* cb = boltCb_.Get();
        ID3D11Buffer* vb = boltVb_.Get();
        const UINT stride = sizeof(BoltVertex), offset = 0;
        ctx->IASetInputLayout(boltLayout_.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetConstantBuffers(4, 1, &cb);
        ctx->PSSetConstantBuffers(4, 1, &cb);
        ctx->VSSetShader(boltVs_.Get(), nullptr, 0);
        ctx->PSSetShader(boltPs_.Get(), nullptr, 0);
        ctx->Draw(count, 0);
        ID3D11Buffer* none = nullptr;
        const UINT zero = 0;
        ctx->VSSetConstantBuffers(4, 1, &none);
        ctx->PSSetConstantBuffers(4, 1, &none);
        ctx->IASetVertexBuffers(0, 1, &none, &zero, &zero);
        ctx->IASetInputLayout(layoutBefore.Get());
        ctx->OMSetBlendState(blendBefore.Get(), factorBefore, maskBefore);
        ctx->RSSetState(rasterBefore.Get());
    }

    // 雨の幕のシェーダーと頂点 (新しいデバイスのたびに作り直す)。
    bool ShaftReady(platform::Gfx& gfx) {
        if (shaftGeneration_ == gfx.Generation() && (shaftVs_ || shaftFailed_)) return shaftVs_ != nullptr;
        shaftGeneration_ = gfx.Generation();
        shaftVs_.Reset();
        shaftPs_.Reset();
        shaftLayout_.Reset();
        shaftCb_.Reset();
        shaftVb_.Reset();
        shaftBlend_.Reset();
        shaftRaster_.Reset();
        shaftFailed_ = false;
        ID3D11Device* device = gfx.D3D();
        if (!device) return false;
        const std::string text = kRainShaftHlsl;
        Ptr<ID3DBlob> vs, ps;
        std::string error;
        D3D11_BUFFER_DESC cd{};
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.ByteWidth = sizeof(ShaftConstants);
        cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_BUFFER_DESC vd{};
        vd.Usage = D3D11_USAGE_DYNAMIC;
        vd.ByteWidth = static_cast<UINT>(kMostShafts * 6 * sizeof(ShaftVertex));
        vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        // 透ける (アルファで重ねる。絵のアルファは濃くなるだけ)。
        D3D11_BLEND_DESC bl{};
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        rd.MultisampleEnable = TRUE;
        const D3D11_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 2, DXGI_FORMAT_R32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (!Compile(text, "ShaftVS", "vs_4_0", vs, error) || !Compile(text, "ShaftPS", "ps_4_0", ps, error) ||
            FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &shaftVs_)) ||
            FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &shaftPs_)) ||
            FAILED(device->CreateInputLayout(layout, 4, vs->GetBufferPointer(), vs->GetBufferSize(), &shaftLayout_)) ||
            FAILED(device->CreateBuffer(&cd, nullptr, &shaftCb_)) || FAILED(device->CreateBuffer(&vd, nullptr, &shaftVb_)) ||
            FAILED(device->CreateBlendState(&bl, &shaftBlend_)) || FAILED(device->CreateRasterizerState(&rd, &shaftRaster_))) {
            log::Error("遠くの雨を描く準備ができません: {}", error);
            shaftVs_.Reset();
            shaftFailed_ = true;
            return false;
        }
        return true;
    }

    // 遠くの雨の幕: カメラのまわりの雲の地図と、降るマスの雪の割合 (答える者が持てば) を聞き、雨の降るマスに雨雲の層から
    // 地面の下まで立てて、後ろから描く。
    void DrawShafts(const space3d::ExtraDrawContext& dc, double seconds, Vec2 wind) {
        if (!shaftVs_ || !cloudsOf_ || !scene_) return;
        RM_PROFILE("天候: 遠くの雨の幕", profile::Category::Draw);
        cloudsOf_(*scene_, dc.eye, shaftMap_);
        // 雪の割合 (降るマスごとに地面の高さと気温を聞く: 重い) は、地図の中身が変わったとき (答える者が snows を空にする)、
        // カメラの高さが変わったとき (地面の無いマスはその高さで聞く)、そのほかはときどき (雲が流れた分・地形を直した分)。
        if (!snowsOf_) {
            shaftMap_.snows.clear();
        } else if (shaftMap_.snows.size() != shaftMap_.rains.size() || !(std::fabs(dc.eye.y - shaftSnowY_) <= 2.f) || ++shaftSnowAge_ >= 60) {
            snowsOf_(shaftMap_, *scene_, shaftRegistry_, &shaftAssets_, dc.eye);
            shaftSnowY_ = dc.eye.y;
            shaftSnowAge_ = 0;
        }
        RainShaftsOf(shaftMap_, kCloudMapCells, kCloudMapCell, dc.eye, shafts_);
        if (shafts_.empty()) return;
        const float top = dc.eye.y + space3d::kRainCloudHeight;
        const float bottom = std::min(dc.eye.y - 40.f, -5.f);  // (地面の下まで: 地面が隠す)
        ShaftQuads(shafts_, dc.eye, bottom, top, wind, shaftVertices_);
        const UINT count = static_cast<UINT>(std::min<size_t>(shaftVertices_.size(), kMostShafts * 6));
        ID3D11DeviceContext* ctx = dc.ctx;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(shaftVb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        std::memcpy(mapped.pData, shaftVertices_.data(), count * sizeof(ShaftVertex));
        ctx->Unmap(shaftVb_.Get(), 0);
        ShaftConstants k{};
        const space3d::Mat4 viewProj = dc.projection * dc.view;
        std::memcpy(k.viewProj, &viewProj.m[0][0], sizeof(k.viewProj));
        k.light[0] = shaftLight_.r, k.light[1] = shaftLight_.g, k.light[2] = shaftLight_.b;
        k.look[0] = static_cast<float>(std::fmod(std::max(seconds, 0.0), 1000.0)), k.look[1] = 8.f, k.look[2] = 30.f, k.look[3] = kShaftReach;
        ctx->UpdateSubresource(shaftCb_.Get(), 0, nullptr, &k, 0, 0);
        // 前の描画のステートは、描いた後に戻す (深度: ExtraDraw が受け取るとおり - テストする、書かない)。
        Ptr<ID3D11BlendState> blendBefore;
        Ptr<ID3D11RasterizerState> rasterBefore;
        Ptr<ID3D11InputLayout> layoutBefore;
        float factorBefore[4] = {};
        UINT maskBefore = 0xFFFFFFFF;
        ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
        ctx->RSGetState(&rasterBefore);
        ctx->IAGetInputLayout(&layoutBefore);
        const float factor[4] = {};
        ctx->OMSetBlendState(shaftBlend_.Get(), factor, 0xFFFFFFFF);
        ctx->RSSetState(shaftRaster_.Get());
        ID3D11Buffer* cb = shaftCb_.Get();
        ID3D11Buffer* vb = shaftVb_.Get();
        const UINT stride = sizeof(ShaftVertex), offset = 0;
        ctx->IASetInputLayout(shaftLayout_.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetConstantBuffers(4, 1, &cb);
        ctx->PSSetConstantBuffers(4, 1, &cb);
        ctx->VSSetShader(shaftVs_.Get(), nullptr, 0);
        ctx->PSSetShader(shaftPs_.Get(), nullptr, 0);
        ctx->Draw(count, 0);
        ID3D11Buffer* none = nullptr;
        const UINT zero = 0;
        ctx->VSSetConstantBuffers(4, 1, &none);
        ctx->PSSetConstantBuffers(4, 1, &none);
        ctx->IASetVertexBuffers(0, 1, &none, &zero, &zero);
        ctx->IASetInputLayout(layoutBefore.Get());
        ctx->OMSetBlendState(blendBefore.Get(), factorBefore, maskBefore);
        ctx->RSSetState(rasterBefore.Get());
    }

    Ptr<ID3D11VertexShader> shaftVs_;
    Ptr<ID3D11PixelShader> shaftPs_;
    Ptr<ID3D11InputLayout> shaftLayout_;
    Ptr<ID3D11Buffer> shaftCb_, shaftVb_;
    Ptr<ID3D11BlendState> shaftBlend_;
    Ptr<ID3D11RasterizerState> shaftRaster_;
    uint64_t shaftGeneration_ = ~uint64_t{0};
    bool shaftFailed_ = false;
    // 雲の地図とその雪の割合に答える者 (null: いない)、地面を聞く口とアセット、このフレームの幕を照らす光、使い回す入れ物。
    void (*cloudsOf_)(const game_production::Scene&, Vec3, PlaceClouds&) = nullptr;
    void (*snowsOf_)(PlaceClouds&, const game_production::Scene&, const RuntimeRegistry*, const game_production::AssetAccess*, Vec3) = nullptr;
    const RuntimeRegistry* shaftRegistry_ = nullptr;
    game_production::AssetAccess shaftAssets_;
    Color shaftLight_{0.42f, 0.42f, 0.46f, 1};
    PlaceClouds shaftMap_;
    float shaftSnowY_ = 0;  // shaftMap_ の雪の割合を聞いたときのカメラの高さと、それから何フレームか
    int shaftSnowAge_ = 0;
    std::vector<RainShaft> shafts_;
    std::vector<ShaftVertex> shaftVertices_;

    Ptr<ID3D11VertexShader> boltVs_;
    Ptr<ID3D11PixelShader> boltPs_;
    Ptr<ID3D11InputLayout> boltLayout_;
    Ptr<ID3D11Buffer> boltCb_, boltVb_;
    Ptr<ID3D11BlendState> boltBlend_;
    Ptr<ID3D11RasterizerState> boltRaster_;
    uint64_t boltGeneration_ = ~uint64_t{0};
    bool boltFailed_ = false;
    bool boltPlaced_ = false;  // 今の稲妻 (boltSeed_) を置いた
    uint32_t boltSeed_ = 0;
    Vec3 boltTop_{}, boltBottom_{};
    std::vector<BoltSegment> boltPath_;
    std::vector<BoltVertex> boltVertices_;

    std::vector<Vec3> directions_;
    std::vector<Precipitation> falls_;
    std::vector<WetWay> wet_;
    // 場所ごとの降り方に答える者 (null: いない) と、このフレームのシーン (DrawFall が格子を聞く)。
    void (*place_)(const game_production::Scene&, Vec3, float, int, WeatherPlace*) = nullptr;
    // エディターで見せる、はじめから積もっている雪 (PrepareFrame が毎フレーム作る)。
    std::vector<WetWay> previewWays_;
    WetMap previewMap_;
    std::vector<WeatherPlace> previewPlaces_;
    // 見本の地図を作ったときの、場所ごとか・最初のマスとカメラの高さ・天候 (同じ間は作り直さない) と、それから何フレームか。
    struct PreviewKey {
        bool place = false;
        int firstX = 0, y = 0, firstZ = 0;  // (y: カメラの高さの 2 m ごとの段)
        WeatherNow now;
        float precipitation = 0, snowMost = 0;
        uint64_t stamp = 0;  // 答える者の印 (WeatherPlaceInfo::cellsStamp)
    };
    static bool SamePreview(const PreviewKey& a, const PreviewKey& b) {
        const WeatherNow &x = a.now, &y = b.now;
        return a.place == b.place && a.firstX == b.firstX && a.y == b.y && a.firstZ == b.firstZ && a.precipitation == b.precipitation && a.snowMost == b.snowMost && a.stamp == b.stamp &&
               x.clouds == y.clouds && x.rain == y.rain && x.snow == y.snow && x.fog == y.fog && x.windX == y.windX && x.windZ == y.windZ &&
               x.snowSpeed == y.snowSpeed;
    }
    std::optional<PreviewKey> previewKey_;
    int previewAge_ = 0;
    // この絵を前に描いたときのカメラ (lastEye_。eyeSeen_: 一度でも描いた) と、PrepareFrame が使ったもの。
    // previewMoving_: Play の前で、カメラが動いた (次のフレームも描き直す)。
    Vec3 lastEye_{}, eyeUsed_{};
    bool eyeSeen_ = false, previewMoving_ = false;
    int framesWithoutEye_ = 0;
    const game_production::Scene* scene_ = nullptr;
    std::vector<int> wetMaps_;
    // 場所ごとの濡れと積雪の地図 (このフレーム。cells が 0: 使わない) とその絵。
    WetMapInfo mapInfo_;
    Ptr<ID3D11Texture2D> wetMapTexture_;
    Ptr<ID3D11ShaderResourceView> wetMapSrv_;
    uint64_t mapGeneration_ = ~uint64_t{0};
    bool mapFailed_ = false;
    std::vector<float> wetMapSent_;  // 最後に wetMapTexture_ へ送った中身 (同じなら送らない: docs/FIX_LIST.md 1-b の 8)
    std::vector<space3d::MapShape> shapes_;
    std::vector<int> movers_;
    space3d::SurfaceTouch surface_;
    std::vector<space3d::ExtraDraw> solids_;
    std::vector<space3d::RenderFrame::MapMemorySettings::Rate> keepRates_;  // RenderFrame::mapMemory: 向きの地図ごと
    std::vector<uint8_t> movingOnly_;  // RenderFrame::mapMovingOnly: 下から見た地図
    int upMap_ = -1;                   // 動く形を下から見たもの (足跡。-1: なし)
    int downMap_ = -1;                 // 雪が積もる先: 上の面、真下に向けて (-1: なし)
    bool anySnow_ = false;
    // 積雪の GPU のもの (LayerReady) と足跡: 2 枚の絵と、最後に描いた方 (trailNow_)。
    // trailCount_ は Play のたびに増える (それぞれ自分の足跡)。trailFill_: このフレームで埋める m。
    struct TrailPicture {
        Ptr<ID3D11Texture2D> texture;
        Ptr<ID3D11ShaderResourceView> srv;
        Ptr<ID3D11RenderTargetView> rtv;
    };
    Ptr<ID3D11VertexShader> layerVs_, trailVs_;
    Ptr<ID3D11PixelShader> layerPs_, trailPs_;
    Ptr<ID3D11Buffer> layerCb_, trailCb_, layerIndices_;
    // 取っておいた雪の面 (MakeBaked・BakeSnow。シェーダーが null: 取っておけない機械) と、計算したときの数と地図の印。
    struct BakedSnow {
        Ptr<ID3D11ComputeShader> cornersCs, pointsCs, trianglesCs;
        Ptr<ID3D11Buffer> corners, points, indices, args;
        Ptr<ID3D11UnorderedAccessView> cornersUav, pointsUav, indicesUav, argsUav;
        Ptr<ID3D11ShaderResourceView> cornersSrv, pointsSrv;
        SnowLayerConstants key{};
        std::vector<uint64_t> stamps;
        bool made = false;
    } baked_;
    uint64_t wetMapSerial_ = 0;  // wetMapTexture_ に送った回数 (中身の印)
    TrailPicture trails_[2];
    size_t trailNow_ = 0;
    uint32_t trailCount_ = 0;
    float trailFill_ = 0;
    bool trailsOn_ = false, trailsCleared_ = false;
    uint64_t layerGeneration_ = ~uint64_t{0};
    bool layerFailed_ = false;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11Buffer> cb_, quadIndices_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11RasterizerState> raster_;
    uint64_t generation_ = ~uint64_t{0};
    bool failed_ = false;
    bool animating_ = false;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldDrawer> CreateWeatherDraw() { return std::make_unique<WeatherDraw>(); }

}  // namespace rm::weather
