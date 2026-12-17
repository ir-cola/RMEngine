// RMAnim2D.h - スクリプトから 2D のコマ送りのアニメーターを動かす (プラグイン ゲーム制作 × 2D アニメーション が提供する)。
//
//   #include "RMAnim2D.h"
//   rm::SpriteAnimator anim(self);        // このエンティティの部品「スプライトのアニメーター」
//   anim.SetFloat("speed", v);  anim.SetTrigger("attack");   // ルール (.rmanim) が状態とクリップを決める
//   anim.PlayClip("jump");  anim.Play("Idle");              // クリップ / 状態へ直接
//   std::string s = anim.State();  int cell = anim.Frame();  bool done = anim.Ended();
//
// コマのイベント (.rmframes で置く) は、そのエンティティのスクリプトの OnEvent に届く (送り手はエンジン)。
#pragma once

#include "RM.h"
#include "RMAnim2DAbi.h"

#include <string>
#include <string_view>

namespace rm {

class SpriteAnimator {
public:
    static constexpr const char* kComponentType = "rm::game_x_animation2d::SpriteAnimator";
    explicit SpriteAnimator(Entity entity) : entity_(entity), api_(Part<RmSpriteAnimatorApi>(RM_PART_SPRITE_ANIMATOR, RM_PART_SPRITE_ANIMATOR_VERSION)) {}

    bool Valid() const { return api_ && api_->has(Api()->ctx, entity_.id) != 0; }

    bool PlayClip(std::string_view clip) const {
        const std::string c(clip);
        return api_ && api_->playClip(Api()->ctx, entity_.id, c.c_str()) != 0;
    }
    bool HasClip(std::string_view clip) const {
        const std::string c(clip);
        return api_ && api_->hasClip(Api()->ctx, entity_.id, c.c_str()) != 0;
    }
    std::string Clip() const { return api_ ? Text(api_->clip) : std::string(); }
    void Pause(bool paused = true) const {
        if (api_) api_->setPaused(Api()->ctx, entity_.id, paused ? 1 : 0);
    }
    void Resume() const { Pause(false); }
    bool Paused() const { return api_ && api_->paused(Api()->ctx, entity_.id) != 0; }
    float Speed() const { return api_ ? api_->speed(Api()->ctx, entity_.id) : 0.0f; }
    void SetSpeed(float speed) const {
        if (api_) api_->setSpeed(Api()->ctx, entity_.id, speed);
    }
    bool Loop() const { return api_ && api_->loop(Api()->ctx, entity_.id) != 0; }
    void SetLoop(bool loop) const {
        if (api_) api_->setLoop(Api()->ctx, entity_.id, loop ? 1 : 0);
    }
    float Time() const { return api_ ? api_->time(Api()->ctx, entity_.id) : 0.0f; }
    void SetTime(float seconds) const {
        if (api_) api_->setTime(Api()->ctx, entity_.id, seconds);
    }
    float Duration() const { return api_ ? api_->duration(Api()->ctx, entity_.id) : 0.0f; }
    bool Ended() const { return api_ && api_->ended(Api()->ctx, entity_.id) != 0; }
    // 今のコマ (画像を切ったセルの番号。無ければ -1)。
    int Frame() const { return api_ ? api_->frame(Api()->ctx, entity_.id) : -1; }

    // --- 状態とルール (.rmanim) ---
    void SetFloat(std::string_view name, float value) const { SetParam(name, value, false); }
    void SetInt(std::string_view name, int value) const { SetParam(name, static_cast<float>(value), false); }
    void SetBool(std::string_view name, bool value) const { SetParam(name, value ? 1.0f : 0.0f, false); }
    void SetTrigger(std::string_view name) const { SetParam(name, 1.0f, true); }
    float GetFloat(std::string_view name) const {
        const std::string n(name);
        return api_ ? api_->param(Api()->ctx, entity_.id, n.c_str()) : 0.0f;
    }
    bool GetBool(std::string_view name) const { return GetFloat(name) != 0.0f; }
    std::string State() const { return api_ ? Text(api_->state) : std::string(); }
    float StateTime() const { return api_ ? api_->stateTime(Api()->ctx, entity_.id) : 0.0f; }
    bool Play(std::string_view state) const {
        const std::string s(state);
        return api_ && api_->playState(Api()->ctx, entity_.id, s.c_str()) != 0;
    }

private:
    void SetParam(std::string_view name, float value, bool trigger) const {
        const std::string n(name);
        if (api_) api_->setParam(Api()->ctx, entity_.id, n.c_str(), value, trigger ? 1 : 0);
    }
    std::string Text(uint32_t (*get)(void*, uint64_t, char*, uint32_t)) const {
        char buf[128];
        const uint32_t n = get(Api()->ctx, entity_.id, buf, sizeof(buf));
        if (n < sizeof(buf)) return std::string(buf, n);
        std::string s(n + 1, '\0');
        get(Api()->ctx, entity_.id, s.data(), n + 1);
        s.resize(n);
        return s;
    }

    Entity entity_;
    const RmSpriteAnimatorApi* api_;
};

}  // namespace rm
