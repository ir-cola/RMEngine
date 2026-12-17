// RMDecals.h - スクリプトからデカールを貼る (弾の跡・足あと。プラグイン デカール が提供する)。
//
// 見本のエンティティに部品「デカール」を付けて、絵・色・大きさ・残す数・消えるまでの秒を決めておく (「置いた場所に貼る」を
// 外すと見本だけになる)。スクリプトからは、その見本で好きな所に貼る:
//
//   #include "RMDecals.h"
//   #include "RMPhysics.h"
//   rm::Physics::RayHit hit;
//   if (rm::Physics::Raycast(from, dir, 100.0f, &hit)) {
//       rm::Decals(holeLook).Stamp(hit.point, hit.normal, rm::Random::Range(0.0f, 360.0f));  // 弾の跡
//   }
//   rm::Decals(holeLook).Clear();     // みな消す
//   int n = rm::Decals(holeLook).Count();
//
// - 貼るのは、その時その場所にあった物 (部品「メッシュ」の形・モデルと地形)。その物が動くと跡も一緒に動く
// - 骨で曲がるモデルには貼らない
// - 「残す数」を超えると古い物から消える。「消えるまでの秒」が 0 でなければ、その秒で薄くなって消える
// - ゲームが動いている間だけ (Play を止めると消える)
// プラグイン デカール がない (または見本に部品「デカール」が無い) と何も起きず、false / 0 を返す。
#pragma once

#include "RM.h"
#include "RMDecalsAbi.h"

namespace rm {

class Decals {
public:
    // エンジンの部品 (Entity::Count<rm::Decals>() など)。
    static constexpr const char* kComponentType = "rm::decals::Decal";
    explicit Decals(Entity look) : look_(look), api_(Part<RmDecalsApi>(RM_PART_DECALS, RM_PART_DECALS_VERSION)) {}

    // 点 `at` に、面の向き `normal` を上にして貼る (`spin`: 面の向きの回りに回す度、`scale`: 大きさの倍率)。
    bool Stamp(Vec3 at, Vec3 normal, float spin = 0.0f, float scale = 1.0f) const {
        const float a[3] = {at.x, at.y, at.z}, n[3] = {normal.x, normal.y, normal.z};
        return api_ && api_->stamp(Api()->ctx, look_.id, a, n, spin, scale) != 0;
    }
    // この見本で貼った物をみな消す。
    void Clear() const {
        if (api_) api_->clear(Api()->ctx, look_.id);
    }
    // この見本で貼って、今残っている数。
    int Count() const { return api_ ? static_cast<int>(api_->count(Api()->ctx, look_.id)) : 0; }

private:
    Entity look_;
    const RmDecalsApi* api_;
};

}  // namespace rm
