#include "rm_engine/game_production/runtime/PhotoMode.h"

#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string_view>

namespace rm::game_production {

namespace {

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;
constexpr float kLookPerDip = 0.15f;      // 右ドラッグで見回す: 1 DIP あたりの度
constexpr float kLookPerSecond = 120.0f;  // パッドの右スティック: 1 秒あたりの度
constexpr float kStickDead = 0.15f;       // スティックの遊び
constexpr float kFast = 3.0f;             // Shift で何倍か

float Finite(float v, float fallback) { return std::isfinite(v) ? v : fallback; }
float Stick(float v) { return std::fabs(v) < kStickDead ? 0.0f : std::clamp(v, -1.0f, 1.0f); }
bool Down(const InputFrame& f, InputControl c) { return ControlValue(f, c) >= 0.5f; }
bool Pressed(const InputFrame& now, const InputFrame& before, InputControl c) { return Down(now, c) && !Down(before, c); }
float Axis(const InputFrame& f, InputControl minus, InputControl plus) { return (Down(f, plus) ? 1.0f : 0.0f) - (Down(f, minus) ? 1.0f : 0.0f); }

}  // namespace

// --- 見た目の値 -------------------------------------------------------------------------------------

float PhotoLookValue(const PhotoLook& look, int which) {
    switch (which) {
        case RM_PHOTO_ZOOM: return look.zoom;
        case RM_PHOTO_EXPOSURE: return look.exposure;
        case RM_PHOTO_FOCUS: return look.focus;
        case RM_PHOTO_BLUR: return look.blur;
        case RM_PHOTO_CONTRAST: return look.contrast;
        case RM_PHOTO_SATURATION: return look.saturation;
        case RM_PHOTO_TEMPERATURE: return look.temperature;
        case RM_PHOTO_VIGNETTE: return look.vignette;
        case RM_PHOTO_FILTER: return static_cast<float>(look.filter);
        default: return 0.0f;
    }
}

void SetPhotoLookValue(PhotoLook& look, int which, float value) {
    if (!std::isfinite(value)) return;
    switch (which) {
        case RM_PHOTO_ZOOM: look.zoom = std::clamp(value, 0.25f, 8.0f); break;
        case RM_PHOTO_EXPOSURE: look.exposure = std::clamp(value, -5.0f, 5.0f); break;
        case RM_PHOTO_FOCUS: look.focus = std::clamp(value, 0.0f, 100000.0f); break;
        case RM_PHOTO_BLUR: look.blur = std::clamp(value, 0.0f, 6.0f); break;
        case RM_PHOTO_CONTRAST: look.contrast = std::clamp(value, 0.0f, 2.0f); break;
        case RM_PHOTO_SATURATION: look.saturation = std::clamp(value, 0.0f, 2.0f); break;
        case RM_PHOTO_TEMPERATURE: look.temperature = std::clamp(value, -100.0f, 100.0f); break;
        case RM_PHOTO_VIGNETTE: look.vignette = std::clamp(value, 0.0f, 1.0f); break;
        case RM_PHOTO_FILTER: look.filter = static_cast<int>(std::clamp(std::lround(value), 0L, 2L)); break;
        default: break;
    }
}

// --- 動かす計算 ---------------------------------------------------------------------------------------

PhotoControls ReadPhotoControls(const InputFrame& now, const InputFrame& before, Vec2 mouse, float dt) {
    PhotoControls c;
    dt = std::max(Finite(dt, 0.0f), 0.0f);
    const auto pad = [&](InputControl k) { return ControlValue(now, k); };
    c.move.x = Axis(now, InputControl::A, InputControl::D) + Axis(now, InputControl::Left, InputControl::Right) + Stick(pad(InputControl::PadLeftStickX));
    c.move.z = Axis(now, InputControl::S, InputControl::W) + Axis(now, InputControl::Down, InputControl::Up) + Stick(pad(InputControl::PadLeftStickY));
    c.move.y = Axis(now, InputControl::Q, InputControl::E) + Axis(now, InputControl::PadLB, InputControl::PadRB);
    c.move = {std::clamp(c.move.x, -1.0f, 1.0f), std::clamp(c.move.y, -1.0f, 1.0f), std::clamp(c.move.z, -1.0f, 1.0f)};
    if (Down(now, InputControl::MouseRight)) {
        c.yaw += Finite(mouse.x, 0) * kLookPerDip;
        c.pitch -= Finite(mouse.y, 0) * kLookPerDip;
    }
    c.yaw += Stick(pad(InputControl::PadRightStickX)) * kLookPerSecond * dt;
    c.pitch += Stick(pad(InputControl::PadRightStickY)) * kLookPerSecond * dt;
    // 寄る: ホイール 1 ノッチで 1.1 倍・RT / LT で 1 秒に 2 倍。
    const float wheel = std::clamp(Finite(now.wheel, 0), -20.0f, 20.0f);
    const float trig = std::clamp(pad(InputControl::PadRT) - pad(InputControl::PadLT), -1.0f, 1.0f);
    c.zoom = std::pow(1.1f, wheel) * std::pow(2.0f, trig * dt);
    c.fast = Down(now, InputControl::Shift) || Down(now, InputControl::PadLeftThumb);
    c.take = Pressed(now, before, InputControl::Space) || Pressed(now, before, InputControl::PadA);
    c.toggleUi = Pressed(now, before, InputControl::H) || Pressed(now, before, InputControl::PadY);
    c.leave = Pressed(now, before, InputControl::Escape) || Pressed(now, before, InputControl::PadB);
    return c;
}

Vec3 PhotoForward(float yaw, float pitch) {
    const float y = Finite(yaw, 0) * kDeg, p = Finite(pitch, 0) * kDeg;
    return {std::sin(y) * std::cos(p), std::sin(p), std::cos(y) * std::cos(p)};
}

Vec2 PhotoAngles(Vec3 f) {
    const float n = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    if (!(n > 1e-6f) || !std::isfinite(n)) return {0, 0};
    const float yaw = (std::fabs(f.x) + std::fabs(f.z) > 1e-6f) ? std::atan2(f.x, f.z) / kDeg : 0.0f;
    return {yaw, std::asin(std::clamp(f.y / n, -1.0f, 1.0f)) / kDeg};
}

Vec3 KeepNear(Vec3 p, Vec3 origin, float limit) {
    if (!(limit > 0) || !std::isfinite(limit)) return p;
    const Vec3 d{p.x - origin.x, p.y - origin.y, p.z - origin.z};
    const float n = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!std::isfinite(n)) return origin;
    if (n <= limit) return p;
    const float k = limit / n;
    return {origin.x + d.x * k, origin.y + d.y * k, origin.z + d.z * k};
}

Vec3 MovePhotoCamera(Vec3 position, const PhotoControls& c, float yaw, float pitch, bool flat, float speed, float dt) {
    const float step = std::max(Finite(speed, 0), 0.0f) * std::max(Finite(dt, 0), 0.0f) * (c.fast ? kFast : 1.0f);
    if (step == 0) return position;
    if (flat) return {position.x + c.move.x * step, position.y + (c.move.z + c.move.y) * step, position.z};
    const Vec3 forward = PhotoForward(yaw, pitch);
    const float y = Finite(yaw, 0) * kDeg;
    const Vec3 right{std::cos(y), 0, -std::sin(y)};
    return {position.x + (forward.x * c.move.z + right.x * c.move.x) * step,
            position.y + (forward.y * c.move.z + c.move.y) * step,
            position.z + (forward.z * c.move.z + right.z * c.move.x) * step};
}

// --- 遊んでいる間 -----------------------------------------------------------------------------------

namespace {

void SendAll(ScriptWorld& w, const char* name, const std::string& text = {}) {
    QueuedEvent q;
    q.name = name;
    q.text = text;
    q.scope = 0;  // (すべての物へ)
    w.events.push_back(std::move(q));
}

int CameraId(uint64_t camera) {
    return camera > 0 && camera <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(camera) : 0;
}

}  // namespace

bool PhotoState::Enter(Scene& scene, ScriptWorld& world, uint64_t cameraEntity) {
    if (active_ || !world.registry) return false;
    if (settings && !settings->photoMode.enabled) return false;
    const int camera = CameraId(cameraEntity);
    GhostPose ghost;
    Pose pose;
    if (camera == 0 || !ReadGhostPose(*world.registry, scene, camera, ghost) || !EntityPose(*world.registry, scene, camera, pose)) return false;
    // その物の空間 (居場所を知っている最初の空間) と、その空間の見た目のつなぎ。
    const PlaceInfo* place = nullptr;
    for (const auto& c : world.registry->Contributions<PlaceInfo>(kPlacePoint)) {
        GhostPose probe;
        if (c.item->ghostRead && c.item->ghostRead(scene, camera, probe)) {
            place = c.item;
            break;
        }
    }
    flat_ = place && std::string_view(place->space) == "2d";
    space_ = nullptr;
    for (const auto& c : world.registry->Contributions<PhotoSpaceInfo>(kPhotoSpacePoint)) {
        if (place && std::string_view(c.item->space) == place->space) space_ = c.item;
    }
    kept_ = space_ && space_->keep ? space_->keep(scene, camera) : std::any{};
    active_ = true;
    switched_ = false;
    camera_ = camera;
    keptPose_ = ghost;
    origin_ = position_ = ghost.position;
    const Vec2 angles = flat_ ? Vec2{0, 0} : PhotoAngles(pose.forward);
    yaw_ = angles.x;
    pitch_ = std::clamp(angles.y, -89.0f, 89.0f);
    limit_ = settings ? settings->photoMode.maxDistance : 0.0f;
    look_ = PhotoLook{};
    keptTimeScale_ = world.timeScale;
    keptUiHidden_ = world.uiHidden;
    world.timeScale = 0;
    world.photoTaken = true;
    SendAll(world, "PhotoModeEntered");
    return true;
}

void PhotoState::Exit(Scene& scene, ScriptWorld& world) {
    if (!active_) return;
    if (scene.Find(camera_) && world.registry) {
        WriteGhostPose(*world.registry, scene, camera_, keptPose_);
        if (space_ && space_->restore && kept_.has_value()) space_->restore(scene, camera_, kept_);
    }
    Left(world);
}

void PhotoState::Left(ScriptWorld& world) {
    active_ = false;
    world.timeScale = keptTimeScale_;
    world.uiHidden = keptUiHidden_;
    kept_.reset();
    space_ = nullptr;
    camera_ = 0;
    SendAll(world, "PhotoModeExited");
}

void PhotoState::Place(Scene& scene, ScriptWorld& world) {
    GhostPose p = keptPose_;
    p.position = position_;
    WriteGhostPose(*world.registry, scene, camera_, p);
    if (space_ && space_->aim && !flat_) space_->aim(scene, camera_, PhotoForward(yaw_, pitch_));
    if (space_ && space_->look && kept_.has_value()) space_->look(scene, camera_, kept_, look_);
}

void PhotoState::Frame(Scene& scene, ScriptWorld& world, const PhotoModeSettings& s, float dt, uint64_t camera) {
    // (デバッグコンソールが打っている間はキーボードを見ない)
    InputFrame now = world.rawNow, before = world.rawBefore;
    if (world.keyboardTaken) {
        ReleaseKeyboard(now);
        ReleaseKeyboard(before);
    }
    const bool toggle = s.enabled && ((s.key != InputControl::None && Pressed(now, before, s.key)) ||
                                      (s.pad != InputControl::None && Pressed(now, before, s.pad)));
    if (active_ && (switched_ || !scene.Find(camera_) || !world.registry)) Left(world);  // (シーンが変わった・カメラが消えた: 戻す物が無い)
    switched_ = false;
    if (!active_) {
        // (出た後: 押していたキーとボタンを離すまで、ゲームに渡さない)
        if (world.photoTaken && !AnyKeyboardKeyDown(world.rawNow) && !Down(world.rawNow, s.pad) && !Down(world.rawNow, InputControl::PadB)) {
            world.photoTaken = false;
        }
        if (toggle) Enter(scene, world, camera);
        if (!active_) return;
        Place(scene, world);
        return;
    }
    const PhotoControls c = ReadPhotoControls(now, before, world.pointerDelta, dt);
    if (toggle || c.leave) {
        Exit(scene, world);
        return;
    }
    world.timeScale = 0;  // (スクリプトが変えても止めたまま)
    world.photoTaken = true;
    if (c.take) world.photoAsked = true;
    if (c.toggleUi) world.uiHidden = !world.uiHidden;
    yaw_ = std::remainder(yaw_ + c.yaw, 360.0f);
    pitch_ = std::clamp(pitch_ + c.pitch, -89.0f, 89.0f);
    look_.zoom = std::clamp(look_.zoom * c.zoom, 0.25f, 8.0f);
    const float unit = space_ && space_->unit && kept_.has_value() ? space_->unit(kept_) : 1.0f;
    position_ = KeepNear(MovePhotoCamera(position_, c, yaw_, pitch_, flat_, s.moveSpeed * unit, dt), origin_, limit_);
    Place(scene, world);
}

namespace {

class PhotoService final : public PlayService {
public:
    explicit PhotoService(const GameSettings* settings) { state.settings = settings; }
    void Frame(const PlayFrame& f) override {
        if (!f.world) return;
        static const PhotoModeSettings kOff{.enabled = false};
        state.Frame(f.scene, *f.world, state.settings ? state.settings->photoMode : kOff, f.dt, f.camera);
    }
    void SceneSwitched(std::span<const int> kept) override {
        (void)kept;
        state.SceneSwitched();
    }
    PhotoState state;
};

ScriptWorld& W(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

int ApiActive(void* ctx) {
    const PhotoState* s = PhotoStateOf(W(ctx));
    return s && s->Active() ? 1 : 0;
}
int ApiEnter(void* ctx) {
    ScriptWorld& w = W(ctx);
    PhotoState* s = PhotoStateOf(w);
    return s && w.scene && s->Enter(*w.scene, w, w.camera) ? 1 : 0;
}
void ApiExit(void* ctx) {
    ScriptWorld& w = W(ctx);
    if (PhotoState* s = PhotoStateOf(w); s && w.scene) s->Exit(*w.scene, w);
}
int ApiTake(void* ctx) {
    ScriptWorld& w = W(ctx);
    if (w.photoFolder.empty()) return 0;
    w.photoAsked = true;
    return 1;
}
void ApiSetUiHidden(void* ctx, int hidden) { W(ctx).uiHidden = hidden != 0; }
int ApiUiHidden(void* ctx) { return W(ctx).uiHidden ? 1 : 0; }
void ApiSetValue(void* ctx, int which, float value) {
    if (PhotoState* s = PhotoStateOf(W(ctx))) SetPhotoLookValue(s->Look(), which, value);
}
float ApiValue(void* ctx, int which) {
    const PhotoState* s = PhotoStateOf(W(ctx));
    return s ? PhotoLookValue(s->Look(), which) : PhotoLookValue(PhotoLook{}, which);
}
void ApiReset(void* ctx) {
    if (PhotoState* s = PhotoStateOf(W(ctx))) s->Look() = PhotoLook{};
}
constexpr RmPhotoApi kTable{&ApiActive, &ApiEnter, &ApiExit, &ApiTake, &ApiSetUiHidden, &ApiUiHidden, &ApiSetValue, &ApiValue, &ApiReset};

}  // namespace

std::unique_ptr<PlayService> CreatePhotoService(const PlayHost& host) { return std::make_unique<PhotoService>(host.settings); }

PhotoState* PhotoStateOf(const ScriptWorld& world) {
    PlayService* s = world.services ? world.services->Find(kPhotoServiceName) : nullptr;
    return s ? &static_cast<PhotoService*>(s)->state : nullptr;
}

const ScriptApiPart& ScriptPhotoPart() {
    static const ScriptApiPart part{RM_PART_PHOTO, RM_PART_PHOTO_VERSION, &kTable};
    return part;
}

std::filesystem::path ProjectPhotoFolder(const std::filesystem::path& project) { return project / L"Library" / L"Screenshots"; }

std::filesystem::path GamePhotoFolder(std::wstring_view exeName) {
    const std::filesystem::path pictures = platform::GetKnownFolder(platform::KnownFolder::Pictures);
    return pictures.empty() ? std::filesystem::path{} : pictures / std::wstring(exeName);
}

}  // namespace rm::game_production
