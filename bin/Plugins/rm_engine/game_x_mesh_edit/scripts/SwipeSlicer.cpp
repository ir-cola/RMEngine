// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ゲーム制作 × 形の加工)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "SwipeSlicer.h"

#include "RM3D.h"
#include "RMPhysics.h"
#include "RMSlice.h"

#include <string>
#include <vector>

namespace rm::game_x_mesh_edit {

namespace {

// 画面の点 p から線分 a-b までの距離 (px)。
float DistanceToSegment(rm::Vec2 p, rm::Vec2 a, rm::Vec2 b) {
    const rm::Vec2 ab = b - a, ap = p - a;
    const float len2 = rm::Dot(ab, ab);
    const float t = len2 > 0 ? rm::Math::Clamp(rm::Dot(ap, ab) / len2, 0.0f, 1.0f) : 0.0f;
    return rm::Length(p - (a + ab * t));
}

// 刃: カメラから a・b へ伸ばした 2 本の光線を含む面。線は物の真ん中を通り、a から b の向きに進む。
rm::Slice::Blade BladeThrough(const SwipeSlicer& s, rm::Vec3 eye, rm::Vec3 da, rm::Vec3 db, rm::Vec3 center) {
    rm::Slice::Blade b;
    b.normal = rm::Normalize(rm::Cross(da, db));
    b.across = rm::Normalize(db - da);
    b.origin = center - b.normal * rm::Dot(center - eye, b.normal);  // (物の真ん中を面へ落とした所)
    b.shape = static_cast<rm::Slice::Shape>(static_cast<int>(s.cut));
    b.height = s.height;
    b.length = 1.0f;
    b.waves = 2;
    return b;
}

}  // namespace

void SwipeSlicer::Tick(rm::Entity self, float dt) {
    (void)self;
    if (resetKey.size() == 1 && resetKey[0] >= 'A' && resetKey[0] <= 'Z' && rm::Input::Pressed(static_cast<int>(resetKey[0]))) {
        rm::Game::LoadScene(rm::Game::SceneIndex());
        return;
    }
    // 初めに斬って見せる: 物理の物ができてから (斬れなければ次のフレームにもう一度。10 フレームまで)。
    if (!started && startTries < 10) {
        ++startTries;
        int cuts = 0;
        for (const rm::Entity e : rm::FindAllWithTag(tag)) {
            if (cuts >= startCuts) break;
            if (rm::Slice::Cuts(e) != 0) continue;
            const rm::Vec3 c = rm::Transform3D(e).WorldPosition();
            rm::Slice::Blade b = rm::Slice::Blade::Plane(c, {1, 0, 0});
            b.across = {0, 1, 0};
            if (rm::Slice::Cut(e, b).ok) ++cuts;
        }
        if (cuts > 0 || startCuts == 0) {
            started = true;
            if (cuts > 0) rm::Log::Info("マウスで斬る: 初めに " + std::to_string(cuts) + " 個斬りました");
        }
    }
    // 投げ上げる。
    if (throwEvery > 0) {
        throwTimer += dt;
        if (throwTimer >= throwEvery) {
            throwTimer = 0;
            std::vector<rm::Entity> whole;
            for (const rm::Entity e : rm::FindAllWithTag(tag)) {
                if (rm::Slice::Cuts(e) == 0) whole.push_back(e);
            }
            if (!whole.empty()) {
                const rm::Entity e = whole[static_cast<size_t>(rm::Random::Range(0, static_cast<int>(whole.size()) - 1))];
                rm::Physics::SetVelocity(e, {rm::Random::Range(-1.5f, 1.5f), throwSpeed, 0});
            }
        }
    }
    // なぞる: 押した所から離した所まで。
    if (!rm::Mouse::OverGame()) return;
    const rm::Vec2 at = rm::Mouse::Position();
    if (rm::Input::Pressed(action.c_str())) {
        dragging = true;
        from = at;
    }
    if (!dragging || !rm::Input::Released(action.c_str())) return;
    dragging = false;
    if (rm::Length(at - from) < minSwipe) return;
    const rm::Camera cam = rm::Camera::Main();
    rm::Vec3 eye, da, db;
    if (!cam.ScreenRay(from, eye, da) || !cam.ScreenRay(at, eye, db)) return;
    int cuts = 0;
    for (const rm::Entity e : rm::FindAllWithTag(tag)) {
        const rm::Vec3 c = rm::Transform3D(e).WorldPosition();
        bool front = false;
        const rm::Vec2 p = cam.WorldToScreen(c, &front);
        if (!front || DistanceToSegment(p, from, at) > reach) continue;
        if (rm::Slice::Cut(e, BladeThrough(*this, eye, da, db, c)).ok) ++cuts;
    }
    if (cuts > 0 && total == 0) rm::Log::Info("マウスで斬る: なぞって " + std::to_string(cuts) + " 個斬りました");
    total += cuts;
}

}  // namespace rm::game_x_mesh_edit
