// RM3D.h - スクリプトから使う 3D の Transform (プラグイン ゲーム制作 × 3D が与える)。
//
//   #include "RM3D.h"
//   rm::Transform3D t(self);
//   rm::Vec3 p = t.Position();            // 親の中での位置 (インスペクターの ローカル)
//   p.y += 1.0f * dt;
//   t.SetPosition(p);
//   t.SetRotation({0, 90, 0});            // 度。X -> Y -> Z の順に回す
//   t.LookAt(rm::Transform3D(target).WorldPosition());   // その +Z (カメラが見る向き) を target に向ける
//   t.Translate({0, 0, speed * dt});      // 自分の軸に沿って (前へ)
//   t.Rotate({0, 90 * dt, 0});            // 自分の軸のまわりに
//   rm::Vec3 ahead = t.Forward();         // ワールドの向き: Forward (+Z), Right (+X), Up (+Y) - 左手系
//
// Transform の無いエンティティ: 取る方は 0 (スケールは 1) を返し、書く方は何もしない。
// Valid() で、Transform があるかどうか分かる。
//
// デバッグ描画 - スクリプトが何をしているか (どこを狙い、何に当たるか) を見るための線。
// ゲームが動いている間、エディターがゲームビューとシーンビューに出す (隠れた部分は薄く)。
// 書き出したゲームでは何もしない (そこでは呼んでもほとんど手間がかからない)。
//   rm::Debug::Line(a, b, {1, 0, 0, 1});              // このフレームだけ
//   rm::Debug::Box(center, {1, 1, 1}, color, 2.0f);   // 2 秒間
//   rm::Debug::Sphere(center, 0.5f, color);
//   rm::Debug::Ray(origin, forward, 10.0f, color);
//   rm::Debug::Text(pos + rm::Vec3{0, 2, 0}, "HP 3");   // 物の上に文字 (画面の文字は RM.h の ScreenText)
//
// カメラと光 (下の rm::Camera / rm::Light。Play の間だけの値):
//   rm::Camera::Main().Shake(0.3f, 0.5f);   rm::Camera::Main().SetFieldOfView(40);
//   rm::Light(lamp).SetEnabled(false);
//
// シーンの空 (空 → 地球の空): その 時刻。
//   rm::Sky::SetHour(18.0f);                          // 夕方
// (天候 - 雨・雪・風 - はプラグイン 天候のもの: #include "RMWeather.h"。)
#pragma once

#include "RM.h"
#include "RM3DAbi.h"

namespace rm {

class Transform3D {
public:
    // エンジンの部品 (Entity::Add / Get / Remove<rm::Transform3D>())。
    static constexpr const char* kComponentType = "rm::space3d::Transform";
    explicit Transform3D(Entity entity)
        : entity_(entity), api_(Part<RmTransform3DApi2>(RM_PART_TRANSFORM3D, RM_PART_TRANSFORM3D_VERSION2)) {}

    // エンティティに Transform がある (かつ、このエンジンに 3D プラグインがある)。
    bool Valid() const {
        float v[3];
        return api_ && api_->get(Api()->ctx, entity_.id, 0, v) != 0;
    }
    Vec3 Position() const { return Get(0, {0, 0, 0}); }
    Vec3 Rotation() const { return Get(1, {0, 0, 0}); }  // 度
    Vec3 Scale() const { return Get(2, {1, 1, 1}); }
    void SetPosition(Vec3 v) const { Set(0, v); }
    void SetRotation(Vec3 degrees) const { Set(1, degrees); }
    void SetScale(Vec3 v) const { Set(2, v); }
    // ワールドでの位置 (親も含める)。
    Vec3 WorldPosition() const {
        float v[3] = {0, 0, 0};
        if (api_) api_->worldPosition(Api()->ctx, entity_.id, v);
        return {v[0], v[1], v[2]};
    }
    // ワールドでこう置く / 回す (親の分を埋め合わせるよう、自分の値を変える)。
    void SetWorldPosition(Vec3 p) const {
        const float f[3] = {p.x, p.y, p.z};
        if (api_) api_->setWorldPosition(Api()->ctx, entity_.id, f);
    }
    Vec3 WorldRotation() const {
        float v[3] = {0, 0, 0};
        if (api_) api_->worldRotation(Api()->ctx, entity_.id, v);
        return {v[0], v[1], v[2]};
    }
    void SetWorldRotation(Vec3 degrees) const {
        const float f[3] = {degrees.x, degrees.y, degrees.z};
        if (api_) api_->setWorldRotation(Api()->ctx, entity_.id, f);
    }
    // 回転をクォータニオンで (親の中 / ワールド)。
    Quat RotationQuat() const { return Quat::Euler(Rotation()); }
    Quat WorldRotationQuat() const { return Quat::Euler(WorldRotation()); }
    void SetRotation(Quat q) const { SetRotation(q.ToEuler()); }

    // その +Z (カメラが見る向き) がワールドの `target` を向くように回し、Y を `up` の方へ向ける。
    void LookAt(Vec3 target, Vec3 up = {0, 1, 0}) const {
        const float t[3] = {target.x, target.y, target.z}, u[3] = {up.x, up.y, up.z};
        if (api_) api_->lookAt(Api()->ctx, entity_.id, t, u);
    }
    void LookAt(Entity target, Vec3 up = {0, 1, 0}) const { LookAt(Transform3D(target).WorldPosition(), up); }

    // 自分の軸がワールドで向く先 (長さ 1): Forward = +Z (見る向き), Right = +X, Up = +Y (左手系)。
    Vec3 Forward() const { return Normalize(Direction(2)); }
    Vec3 Right() const { return Normalize(Direction(0)); }
    Vec3 Up() const { return Normalize(Direction(1)); }
    // 自分の空間 (子から見たもの) の点をワールドへ。
    Vec3 TransformPoint(Vec3 local) const {
        float m[16];
        if (!api_ || !api_->worldMatrix(Api()->ctx, entity_.id, m)) return local;
        return {m[0] * local.x + m[4] * local.y + m[8] * local.z + m[12], m[1] * local.x + m[5] * local.y + m[9] * local.z + m[13],
                m[2] * local.x + m[6] * local.y + m[10] * local.z + m[14]};
    }

    // `delta` だけ動かす: 自分の軸に沿って (self = true: {0, 0, 1} が前)、またはワールドの軸に沿って。
    void Translate(Vec3 delta, bool self = true) const {
        if (self) {
            SetPosition(Position() + RotationQuat() * delta);
        } else {
            SetWorldPosition(WorldPosition() + delta);
        }
    }
    // `degrees` だけ回す (X -> Y -> Z)。自分の軸 (self) かワールドの軸のまわりに。
    void Rotate(Vec3 degrees, bool self = true) const {
        if (self) {
            SetRotation(RotationQuat() * Quat::Euler(degrees));
        } else {
            SetWorldRotation((Quat::Euler(degrees) * WorldRotationQuat()).ToEuler());
        }
    }
    // `point` を通る `axis` (どちらもワールド) のまわりに `degrees` だけ回す: 点のまわりを回るので位置も動く。
    void RotateAround(Vec3 point, Vec3 axis, float degrees) const {
        const Quat q = Quat::AngleAxis(degrees, axis);
        SetWorldPosition(point + q * (WorldPosition() - point));
        SetWorldRotation((q * WorldRotationQuat()).ToEuler());
    }

private:
    // ワールド行列の 1 列 (軸。スケール込み)。
    Vec3 Direction(int column) const {
        float m[16];
        if (!api_ || !api_->worldMatrix(Api()->ctx, entity_.id, m)) {
            return column == 0 ? Vec3{1, 0, 0} : column == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        }
        return {m[column * 4 + 0], m[column * 4 + 1], m[column * 4 + 2]};
    }
    Vec3 Get(int which, Vec3 fallback) const {
        float v[3] = {fallback.x, fallback.y, fallback.z};
        if (api_ && api_->get(Api()->ctx, entity_.id, which, v)) return {v[0], v[1], v[2]};
        return fallback;
    }
    void Set(int which, Vec3 v) const {
        const float f[3] = {v.x, v.y, v.z};
        if (api_) api_->set(Api()->ctx, entity_.id, which, f);
    }

    Entity entity_;
    const RmTransform3DApi2* api_;
};

// エンティティの カメラ をスクリプトから (持たないエンティティでは何も起きない: Valid())。値は Play の間だけ
// (止めるとインスペクターの値に戻る)。
//   rm::Camera cam = rm::Camera::Main();       // ゲームが今見ているカメラ
//   cam.SetFieldOfView(40);                    // 寄る (透視)
//   cam.Shake(0.3f, 0.5f);                     // 0.3 単位まで、0.5 秒で弱まる揺れ
//   cam.KeepLookingAt(boss);                   // StopLooking() まで向け続ける
//   rm::Vec2 p = cam.WorldToScreen(enemyPos);  // 画面のどこに映るか (DIP)
class Camera {
public:
    static constexpr const char* kComponentType = "rm::game_x_3d::Camera";
    explicit Camera(Entity entity) : entity_(entity), api_(Part<RmCamera3DApi>(RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION)) {}
    // ゲームが今見ているカメラ (rm::Game::Camera())。
    static Camera Main() { return Camera(Game::Camera()); }

    bool Valid() const { return api_ && api_->has(Api()->ctx, entity_.id) != 0; }
    Entity GetEntity() const { return entity_; }
    // ゲームがこのカメラで見る (rm::Game::SetCamera)。
    void Use() const { Game::SetCamera(entity_); }

    // 透視のときの画角 (度。画面の縦に見える角度、1..179)。小さいほど寄る。
    float FieldOfView() const { return Get(RM_CAMERA3D_FIELD_OF_VIEW); }
    void SetFieldOfView(float degrees) const { Set(RM_CAMERA3D_FIELD_OF_VIEW, degrees); }
    // 平行投影 (遠くても同じ大きさ) か、透視か。
    bool Orthographic() const { return api_ && api_->orthographic(Api()->ctx, entity_.id) != 0; }
    void SetOrthographic(bool on) const {
        if (api_) api_->setOrthographic(Api()->ctx, entity_.id, on ? 1 : 0);
    }
    // 平行投影のときの見える大きさ (画面の縦に映る長さの半分)。
    float OrthographicSize() const { return Get(RM_CAMERA3D_ORTHO_SIZE); }
    void SetOrthographicSize(float size) const { Set(RM_CAMERA3D_ORTHO_SIZE, size); }
    // 近い面 / 遠い面: これより近い / 遠い物は映らない。
    float NearClip() const { return Get(RM_CAMERA3D_NEAR); }
    void SetNearClip(float distance) const { Set(RM_CAMERA3D_NEAR, distance); }
    float FarClip() const { return Get(RM_CAMERA3D_FAR); }
    void SetFarClip(float distance) const { Set(RM_CAMERA3D_FAR, distance); }
    // 背景の色 (自分の色を使っていなければ、ゲームの設定の「背景の色」で塗る)。SetBackground はカメラの色に切り替える。
    Color Background() const {
        float c[4] = {0, 0, 0, 1};
        if (api_) api_->background(Api()->ctx, entity_.id, c);
        return {c[0], c[1], c[2], c[3]};
    }
    bool OwnBackground() const {
        float c[4];
        return api_ && api_->background(Api()->ctx, entity_.id, c) != 0;
    }
    void SetBackground(Color color) const {
        const float c[4] = {color.r, color.g, color.b, color.a};
        if (api_) api_->setBackground(Api()->ctx, entity_.id, c);
    }
    void UseGameBackground() const {
        if (api_) api_->useGameBackground(Api()->ctx, entity_.id);
    }

    // 揺らす: 映すときだけずらす (Transform は変えない)。`strength`: 一番強いときのずれ (単位)、`seconds` 秒で 0 に。
    // 揺れている間にまた呼ぶと、今の揺れより強いときだけ置き換える (弱い揺れで強い揺れが消えない)。
    void Shake(float strength, float seconds) const {
        if (api_) api_->shake(Api()->ctx, entity_.id, strength, seconds);
    }
    void StopShake() const {
        if (api_) api_->stopShake(Api()->ctx, entity_.id);
    }
    // 今の揺れの強さ (0: 揺れていない)。
    float Shaking() const { return api_ ? api_->shaking(Api()->ctx, entity_.id) : 0.0f; }

    // 今 1 回、その +Z (見る向き) を `target` へ向ける (rm::Transform3D::LookAt と同じ)。
    void LookAt(Vec3 target, Vec3 up = {0, 1, 0}) const { Transform3D(entity_).LookAt(target, up); }
    void LookAt(Entity target, Vec3 up = {0, 1, 0}) const { Transform3D(entity_).LookAt(target, up); }
    // StopLooking() まで毎フレーム向け続ける (動く物を追う。イベントの演出)。位置は変えない。
    void KeepLookingAt(Entity target) const {
        const float p[3] = {0, 0, 0};
        if (api_) api_->keepLookingAt(Api()->ctx, entity_.id, target.id, p);
    }
    void KeepLookingAt(Vec3 point) const {
        const float p[3] = {point.x, point.y, point.z};
        if (api_) api_->keepLookingAt(Api()->ctx, entity_.id, 0, p);
    }
    void StopLooking() const {
        if (api_) api_->stopLooking(Api()->ctx, entity_.id);
    }
    bool Looking() const { return api_ && api_->looking(Api()->ctx, entity_.id) != 0; }

    // 世界の点がゲームの画面のどこに映るか (DIP、左上が (0, 0)、y は下向き)。カメラが画面全体に映すとき。
    // `inFront`: カメラの前にあるか (後ろの点は画面に映らない)。
    Vec2 WorldToScreen(Vec3 world, bool* inFront = nullptr) const {
        const float w[3] = {world.x, world.y, world.z};
        float out[3] = {0, 0, 0};
        const bool front = api_ && api_->worldToScreen(Api()->ctx, entity_.id, w, out) != 0;
        if (inFront) *inFront = front;
        return {out[0], out[1]};
    }
    // 画面の点 (rm::Mouse::Position() など) を通ってカメラから世界へ伸びる光線 (rm::Physics::Raycast に渡す)。
    // `direction` は長さ 1。false: カメラが無い。
    bool ScreenRay(Vec2 screen, Vec3& origin, Vec3& direction) const {
        const float s[2] = {screen.x, screen.y};
        float o[3] = {0, 0, 0}, d[3] = {0, 0, 1};
        const bool ok = api_ && api_->screenRay(Api()->ctx, entity_.id, s, o, d) != 0;
        origin = {o[0], o[1], o[2]};
        direction = {d[0], d[1], d[2]};
        return ok;
    }

private:
    float Get(int which) const { return api_ ? api_->get(Api()->ctx, entity_.id, which) : 0.0f; }
    void Set(int which, float v) const {
        if (api_) api_->set(Api()->ctx, entity_.id, which, v);
    }
    Entity entity_;
    const RmCamera3DApi* api_;
};

// エンティティの 光 をスクリプトから (持たないエンティティでは何も起きない: Valid())。向きと位置は Transform3D で。
//   rm::Light lamp(self);
//   lamp.SetEnabled(!lamp.Enabled());       // 点ける / 消す (物は出たまま)
//   lamp.SetIntensity(2.0f);  lamp.SetColor({1, 0.8f, 0.6f, 1});  lamp.SetRange(15);
class Light {
public:
    static constexpr const char* kComponentType = "rm::game_x_3d::Light";
    enum class Kind { Directional = 0, Point = 1, Spot = 2 };  // 平行光 / 点光源 / スポット
    explicit Light(Entity entity) : entity_(entity), api_(Part<RmLight3DApi>(RM_PART_LIGHT3D, RM_PART_LIGHT3D_VERSION)) {}

    bool Valid() const { return api_ && api_->has(Api()->ctx, entity_.id) != 0; }
    // 点ける / 消す (消した光は照らさず、影も落とさない)。
    bool Enabled() const { return api_ && api_->enabled(Api()->ctx, entity_.id) != 0; }
    void SetEnabled(bool on) const {
        if (api_) api_->setEnabled(Api()->ctx, entity_.id, on ? 1 : 0);
    }
    Kind GetKind() const { return static_cast<Kind>(api_ ? api_->kind(Api()->ctx, entity_.id) : 0); }
    void SetKind(Kind kind) const {
        if (api_) api_->setKind(Api()->ctx, entity_.id, static_cast<int>(kind));
    }
    Color GetColor() const {
        float c[4] = {1, 1, 1, 1};
        if (api_) api_->color(Api()->ctx, entity_.id, c);
        return {c[0], c[1], c[2], c[3]};
    }
    void SetColor(Color color) const {
        const float c[4] = {color.r, color.g, color.b, color.a};
        if (api_) api_->setColor(Api()->ctx, entity_.id, c);
    }
    float Intensity() const { return Get(RM_LIGHT3D_INTENSITY); }
    void SetIntensity(float v) const { Set(RM_LIGHT3D_INTENSITY, v); }
    // 届く距離 (点光源とスポット: ここで光が 0 になる)。
    float Range() const { return Get(RM_LIGHT3D_RANGE); }
    void SetRange(float v) const { Set(RM_LIGHT3D_RANGE, v); }
    // 円すいの全体の角度 (度。スポット)。
    float SpotAngle() const { return Get(RM_LIGHT3D_SPOT_ANGLE); }
    void SetSpotAngle(float degrees) const { Set(RM_LIGHT3D_SPOT_ANGLE, degrees); }
    bool CastShadows() const { return api_ && api_->castShadows(Api()->ctx, entity_.id) != 0; }
    void SetCastShadows(bool on) const {
        if (api_) api_->setCastShadows(Api()->ctx, entity_.id, on ? 1 : 0);
    }

private:
    float Get(int which) const { return api_ ? api_->get(Api()->ctx, entity_.id, which) : 0.0f; }
    void Set(int which, float v) const {
        if (api_) api_->set(Api()->ctx, entity_.id, which, v);
    }
    Entity entity_;
    const RmLight3DApi* api_;
};

namespace Debug {
namespace detail {
inline const RmDebug3DApi* Api3D() {
    static const RmDebug3DApi* api = Part<RmDebug3DApi>(RM_PART_DEBUG3D, RM_PART_DEBUG3D_VERSION);  // エンジンのもの。ずっと使う
    return api;
}
}  // namespace detail

// a から b への線 (ワールド単位)。`seconds` 秒間 (0: このフレームだけ)。
inline void Line(Vec3 a, Vec3 b, Color color = {}, float seconds = 0) {
    const float pa[3] = {a.x, a.y, a.z}, pb[3] = {b.x, b.y, b.z}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug3DApi* d = detail::Api3D()) d->line(Api()->ctx, pa, pb, c, seconds);
}
// ワールドの軸に沿った箱の辺: その中心と大きさ。
inline void Box(Vec3 center, Vec3 size, Color color = {}, float seconds = 0) {
    const float p[3] = {center.x, center.y, center.z}, s[3] = {size.x, size.y, size.z}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug3DApi* d = detail::Api3D()) d->box(Api()->ctx, p, s, c, seconds);
}
// 3 つの円で描く球 (各軸に 1 つずつ)。
inline void Sphere(Vec3 center, float radius, Color color = {}, float seconds = 0) {
    const float p[3] = {center.x, center.y, center.z}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug3DApi* d = detail::Api3D()) d->sphere(Api()->ctx, p, radius, c, seconds);
}
// `origin` から `direction` の向きに `length` だけ (direction の長さは何でもよい。0 なら何も描かない)。
inline void Ray(Vec3 origin, Vec3 direction, float length, Color color = {}, float seconds = 0) {
    const float o[3] = {origin.x, origin.y, origin.z}, v[3] = {direction.x, direction.y, direction.z}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug3DApi* d = detail::Api3D()) d->ray(Api()->ctx, o, v, length, c, seconds);
}
// 世界の `at` の上に文字 (画面へ映した所が文字の真ん中の下。カメラの後ろなら出ない)。`size`: 文字の大きさ (DIP)。
inline void Text(Vec3 at, std::string_view text, Color color = {}, float size = 14, float seconds = 0) {
    detail::Text(RM_DEBUG_TEXT_3D, at.x, at.y, at.z, text, color, size, seconds);
}
}  // namespace Debug

// シーンの 空 (地球の空): その 時刻 (0 .. 24)。すぐ変わる。
namespace Sky {
namespace detail {
inline const RmSky3DApi2* ApiSky() {
    static const RmSky3DApi2* api = Part<RmSky3DApi2>(RM_PART_SKY3D, RM_PART_SKY3D_VERSION2);
    return api;
}
}  // namespace detail

// シーンに空がある (かつ、このエンジンに 3D プラグインがある)。
inline bool Valid() {
    float h = 0;
    return detail::ApiSky() && detail::ApiSky()->hour(Api()->ctx, &h) != 0;
}
inline void SetHour(float hour) {
    if (const RmSky3DApi2* s = detail::ApiSky()) s->setHour(Api()->ctx, hour);
}
inline float Hour() {
    float h = 12;
    if (const RmSky3DApi2* s = detail::ApiSky()) s->hour(Api()->ctx, &h);
    return h;
}
}  // namespace Sky

}  // namespace rm
