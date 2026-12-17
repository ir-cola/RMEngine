// RM2D.h - スクリプト用の 2D の Transform (プラグイン ゲーム制作 × 2D が提供する)。
//
//   #include "RM2D.h"
//   rm::Transform2D t(self);
//   rm::Vec2 p = t.Position();     // 親の中での位置
//   p.x += 2.0f * dt;
//   t.SetPosition(p);
//   t.SetRotation(t.Rotation() + 90.0f * dt);   // 度、反時計回りが +
//   t.LookAt(rm::Transform2D(target).WorldPosition());   // 右 (+X) を目標に向ける
//
// スプライトのアニメーション:
//   rm::SpriteAnimation anim(self);
//   anim.SetFrames({4, 5, 6, 7});   anim.Play();          // 走り: そのセルを、始めから
//   anim.SetSpeed(12);  anim.Pause();  anim.Stop();       // 1 秒のコマ数 / 止めておく / 最初に戻る
//   if (!anim.Playing()) ...                              // ループしないものが終わりに着いた
//
// Transform 2D のないエンティティ: ゲッターは 0 を返し (拡大縮小は 1)、セッターは何もしない。
//
// デバッグ描画 - スクリプトが何をしているか見るための平面上の線。Play 中、エディターはゲームビューと
// シーンビューの上にこれを出す。書き出したゲームは何もしない。
//   rm::Debug::Line(a, b, {1, 0, 0, 1});             // このフレームだけ
//   rm::Debug::Rect(center, {2, 1}, color, 2.0f);    // 2 秒間
//   rm::Debug::Circle(center, 0.5f, color);
//   rm::Debug::Text(pos + rm::Vec2{0, 1}, "HP 3");  // 物の上に文字
#pragma once

#include "RM.h"
#include "RM2DAbi.h"

namespace rm {

class Transform2D {
public:
    // エンジンの部品 (Entity::Add / Get / Remove<rm::Transform2D>())。
    static constexpr const char* kComponentType = "rm::space2d::Transform2D";
    explicit Transform2D(Entity entity)
        : entity_(entity), api_(Part<RmTransform2DApi2>(RM_PART_TRANSFORM2D, RM_PART_TRANSFORM2D_VERSION2)) {}

    // エンティティに Transform 2D がある (そしてこのエンジンに 2D プラグインがある)。
    bool Valid() const {
        float v[2];
        return api_ && api_->get(Api()->ctx, entity_.id, 0, v) != 0;
    }
    Vec2 Position() const { return Get(0, {0, 0}); }
    float Rotation() const { return Get(1, {0, 0}).x; }
    Vec2 Scale() const { return Get(2, {1, 1}); }
    void SetPosition(Vec2 v) const { Set(0, v); }
    void SetRotation(float degrees) const { Set(1, {degrees, 0}); }
    void SetScale(Vec2 v) const { Set(2, v); }
    // ワールドでの値 (親を含む): 設定すると、親の分を埋め合わせるように自分の値を変える。
    Vec2 WorldPosition() const { return World(0, {0, 0}); }
    float WorldRotation() const { return World(1, {0, 0}).x; }
    Vec2 WorldScale() const { return World(2, {1, 1}); }
    void SetWorldPosition(Vec2 v) const { SetWorld(0, v); }
    void SetWorldRotation(float degrees) const { SetWorld(1, {degrees, 0}); }
    // 右 (+X) がワールドの `target` を向くように回す。
    void LookAt(Vec2 target) const {
        const float t[2] = {target.x, target.y};
        if (api_) api_->lookAt(Api()->ctx, entity_.id, t);
    }
    void LookAt(Entity target) const { LookAt(Transform2D(target).WorldPosition()); }
    // 右 (+X) と上 (+Y) がワールドでどちらを向くか (長さ 1)。
    Vec2 Right() const { return FromAngle(WorldRotation()); }
    Vec2 Up() const { return FromAngle(WorldRotation() + 90.0f); }
    // `delta` だけ動かす: 自分の軸に沿って (self) か、ワールドの軸に沿って。
    void Translate(Vec2 delta, bool self = true) const {
        if (self) {
            SetPosition(Position() + Rotate(delta, Rotation()));
        } else {
            SetWorldPosition(WorldPosition() + delta);
        }
    }

private:
    Vec2 World(int which, Vec2 fallback) const {
        float v[2] = {fallback.x, fallback.y};
        if (api_ && api_->worldGet(Api()->ctx, entity_.id, which, v)) return {v[0], v[1]};
        return fallback;
    }
    void SetWorld(int which, Vec2 v) const {
        const float f[2] = {v.x, v.y};
        if (api_) api_->worldSet(Api()->ctx, entity_.id, which, f);
    }
    Vec2 Get(int which, Vec2 fallback) const {
        float v[2] = {fallback.x, fallback.y};
        if (api_ && api_->get(Api()->ctx, entity_.id, which, v)) return {v[0], v[1]};
        return fallback;
    }
    void Set(int which, Vec2 v) const {
        const float f[2] = {v.x, v.y};
        if (api_) api_->set(Api()->ctx, entity_.id, which, f);
    }

    Entity entity_;
    const RmTransform2DApi2* api_;
};

// エンティティの スプライトのアニメーション をスクリプトから (持たないエンティティでは何も起きない: Valid())。
class SpriteAnimation {
public:
    explicit SpriteAnimation(Entity entity)
        : entity_(entity), api_(Part<RmSpriteAnimationApi>(RM_PART_SPRITE_ANIMATION, RM_PART_SPRITE_ANIMATION_VERSION)) {}
    bool Valid() const { return api_ && api_->has(Api()->ctx, entity_.id) != 0; }
    // オン (一時停止 / 停止していたら、また動く)。fromStart: 最初のステップから。
    void Play(bool fromStart = false) const {
        if (api_) api_->play(Api()->ctx, entity_.id, fromStart ? 1 : 0);
    }
    void Pause(bool paused = true) const {
        if (api_) api_->pause(Api()->ctx, entity_.id, paused ? 1 : 0);
    }
    void Stop() const {
        if (api_) api_->stop(Api()->ctx, entity_.id);
    }
    // 1 秒のコマ数.
    float Speed() const { return api_ ? api_->speed(Api()->ctx, entity_.id) : 0.0f; }
    void SetSpeed(float framesPerSecond) const {
        if (api_) api_->setSpeed(Api()->ctx, entity_.id, framesPerSecond);
    }
    bool Loop() const { return api_ && api_->loop(Api()->ctx, entity_.id) != 0; }
    void SetLoop(bool loop) const {
        if (api_) api_->setLoop(Api()->ctx, entity_.id, loop ? 1 : 0);
    }
    // コマの並び: 順に見せるスプライトのセル (空: すべて、0 から)。始めから再生する。
    void SetFrames(const std::vector<int>& cells) const {
        if (api_) api_->setFrames(Api()->ctx, entity_.id, cells.data(), static_cast<uint32_t>(cells.size()));
    }
    // 今の コマの並び での位置 (0 = 最初)、と、そこへのジャンプ。
    int Frame() const { return api_ ? api_->step(Api()->ctx, entity_.id) : 0; }
    void SetFrame(int step) const {
        if (api_) api_->setStep(Api()->ctx, entity_.id, step);
    }
    // 動いている: 一時停止も停止もしておらず、ループしないものの最後のステップでもない。
    bool Playing() const { return api_ && api_->playing(Api()->ctx, entity_.id) != 0; }

private:
    Entity entity_;
    const RmSpriteAnimationApi* api_;
};

// エンティティの カメラ (2D) をスクリプトから (持たないエンティティでは何も起きない: Valid())。値は Play の間だけ。
//   rm::Camera2D cam = rm::Camera2D::Main();     // ゲームが今見ているカメラ
//   cam.SetSize(cam.Size() * 0.5f);              // 2 倍に寄る
//   rm::Vec2 half = cam.HalfExtent();            // 今のゲーム画面で見える範囲の半分 (横・縦)
//   cam.Shake(0.2f, 0.4f);                       // 0.2 単位まで、0.4 秒で弱まる揺れ
//   rm::Vec2 p = cam.ScreenToWorld(rm::Mouse::Position());   // マウスの下の平面の点
class Camera2D {
public:
    static constexpr const char* kComponentType = "rm::game_x_2d::Camera2D";
    explicit Camera2D(Entity entity) : entity_(entity), api_(Part<RmCamera2DApi2>(RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION2)) {}
    // ゲームが今見ているカメラ (rm::Game::Camera())。
    static Camera2D Main() { return Camera2D(Game::Camera()); }
    bool Valid() const { return api_ && api_->v1.has(Api()->ctx, entity_.id) != 0; }
    Entity GetEntity() const { return entity_; }
    // ゲームがこのカメラで見る (rm::Game::SetCamera)。
    void Use() const { Game::SetCamera(entity_); }
    // 見える大きさ: 画面の縦に映る長さの半分 (単位)。小さいほど大きく映る。
    float Size() const { return api_ ? api_->v1.size(Api()->ctx, entity_.id) : 0.0f; }
    void SetSize(float size) const {
        if (api_) api_->v1.setSize(Api()->ctx, entity_.id, size);
    }
    // 今のゲーム画面の形 (幅 / 高さ) で見える範囲の半分。カメラの場所 (Transform 2D) を真ん中に、この分だけ上下左右が映る。
    Vec2 HalfExtent() const {
        float v[2] = {0, 0};
        if (api_) api_->v1.halfExtent(Api()->ctx, entity_.id, v);
        return {v[0], v[1]};
    }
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
    // 揺らす: 映すときだけずらす (Transform 2D は変えない)。`strength`: 一番強いときのずれ (単位)、`seconds` 秒で 0 に。
    // 揺れている間にまた呼ぶと、今の揺れより強いときだけ置き換える。
    void Shake(float strength, float seconds) const {
        if (api_) api_->shake(Api()->ctx, entity_.id, strength, seconds);
    }
    void StopShake() const {
        if (api_) api_->stopShake(Api()->ctx, entity_.id);
    }
    float Shaking() const { return api_ ? api_->shaking(Api()->ctx, entity_.id) : 0.0f; }
    // 平面の点がゲームの画面のどこに映るか (DIP、左上が (0, 0)、y は下向き)、とその逆。カメラが画面全体に映すとき。
    Vec2 WorldToScreen(Vec2 world) const {
        const float w[2] = {world.x, world.y};
        float out[2] = {0, 0};
        if (api_) api_->worldToScreen(Api()->ctx, entity_.id, w, out);
        return {out[0], out[1]};
    }
    Vec2 ScreenToWorld(Vec2 screen) const {
        const float s[2] = {screen.x, screen.y};
        float out[2] = {0, 0};
        if (api_) api_->screenToWorld(Api()->ctx, entity_.id, s, out);
        return {out[0], out[1]};
    }

private:
    Entity entity_;
    const RmCamera2DApi2* api_;
};

namespace Debug {
namespace detail {
inline const RmDebug2DApi* Api2D() {
    static const RmDebug2DApi* api = Part<RmDebug2DApi>(RM_PART_DEBUG2D, RM_PART_DEBUG2D_VERSION);  // エンジンのもの、ずっと
    return api;
}
}  // namespace detail

// a から b への線 (平面の単位)、`seconds` 秒間 (0: このフレームだけ)。
inline void Line(Vec2 a, Vec2 b, Color color = {}, float seconds = 0) {
    const float pa[2] = {a.x, a.y}, pb[2] = {b.x, b.y}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug2DApi* d = detail::Api2D()) d->line(Api()->ctx, pa, pb, c, seconds);
}
// 平面の軸に沿った長方形の辺: その真ん中と大きさ。
inline void Rect(Vec2 center, Vec2 size, Color color = {}, float seconds = 0) {
    const float p[2] = {center.x, center.y}, s[2] = {size.x, size.y}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug2DApi* d = detail::Api2D()) d->rect(Api()->ctx, p, s, c, seconds);
}
inline void Circle(Vec2 center, float radius, Color color = {}, float seconds = 0) {
    const float p[2] = {center.x, center.y}, c[4] = {color.r, color.g, color.b, color.a};
    if (const RmDebug2DApi* d = detail::Api2D()) d->circle(Api()->ctx, p, radius, c, seconds);
}
// 平面の `at` の上に文字 (そこが文字の真ん中の下)。`size`: 文字の大きさ (DIP)。画面の文字は RM.h の ScreenText。
inline void Text(Vec2 at, std::string_view text, Color color = {}, float size = 14, float seconds = 0) {
    detail::Text(RM_DEBUG_TEXT_2D, at.x, at.y, 0, text, color, size, seconds);
}
}  // namespace Debug

}  // namespace rm
