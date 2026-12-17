// RMVehicle.h - スクリプト用の乗り物 (プラグイン 乗り物 が提供する。中身は Jolt Physics の VehicleConstraint)。
//
// 剛体 (動く) とコライダーの付いた物に、部品「乗り物」を付ける (タイヤの位置・エンジン・ギア・サスペンション)。
// 動かすのはテンプレートのスクリプト「乗り物の操作」(アクションで) か、自分のスクリプトから:
//
//   #include "RMVehicle.h"
//   rm::Vehicle::SetInput(car, accel, steer);            // アクセル (-1..1。- でバック)・ハンドル (-1..1。+ が右)
//   rm::Vehicle::SetInput(car, 0, 0, 1.0f);              // ブレーキ (0..1)
//   rm::Vehicle::SetInput(car, 0, 0, 0, 1.0f);           // ハンドブレーキ (0..1。「ハンドブレーキが効く」タイヤ)
//   rm::Vehicle::SetGear(car, 2);                        // ギアが「手で替える」のとき (1..: 前・-1: バック・0: ニュートラル)
//   rm::Vehicle::State s = rm::Vehicle::GetState(car);   // s.speed (m/s)・s.rpm・s.gear・s.wheelsOnGround・s.running・s.kind
//   rm::Vehicle::SetFlight(plane, 1.0f, pitch, roll, yaw); // 飛行機: 推力 0..1・機首 (+ 上げる)・傾き (+ 右)・向き (+ 右)
//                                                          // (地上のブレーキは SetInput(plane, 0, 0, brake))。s.throttle・s.altitude
//   rm::Entity car = rm::Vehicle::NearestFree(pos, 3.5f); // 近くの空いた乗り物 (中心まで 3.5 m 以内。無い: 無効)
//   rm::Vehicle::Board(car, self);                       // 乗る (次のフレームの初めに座席へ。体の部品を外し、スクリプトの
//                                                        //   enabled をオフ)。s.driver が乗っている人
//   rm::Vehicle::Leave(rm::Vehicle::RidingIn(self));     // 降りる (降りる位置へ。外した物を戻す)
//
// - 入力は変えるまで続く (毎フレーム入れ直してよい)。走っている向きと逆にアクセルを押すと、止まるまではブレーキになる
// - 様子は直近の物理の刻みの後の値
// プラグイン 乗り物 がない (または部品「乗り物」の無い物) と何も起きず、false / 0 を返す。
#pragma once

#include "RM.h"
#include "RMVehicleAbi.h"

namespace rm {
namespace Vehicle {

namespace detail {
inline const RmVehicleApi* Get() { return Part<RmVehicleApi>(RM_PART_VEHICLE, RM_PART_VEHICLE_VERSION); }
}  // namespace detail

enum class Kind { Car = 0, Motorcycle = 1, Airplane = 2, Bicycle = 3 };

struct State {
    float speed = 0;         // 前向きの速さ (m/s。バックは -)
    float rpm = 0;           // エンジンの回転数 (自転車: こぐ速さ = ペダルの回転数。こいでいない: 0)
    int gear = 0;            // 1..: 前・-1: バック・0: ニュートラル
    int wheelsOnGround = 0;  // 地面に着いているタイヤ
    bool running = false;    // 物理の中で動いている
    Kind kind = Kind::Car;   // 部品の種類
    float throttle = 0;      // 飛行機: 今の推力 0..1
    float altitude = 0;      // 飛行機: 重心の世界の Y (m)
    Entity driver;           // 乗っている人 (いない: 無効)
};

inline bool SetInput(Entity vehicle, float forward, float right, float brake = 0, float handBrake = 0) {
    const RmVehicleApi* t = detail::Get();
    return t && t->setInput(Api()->ctx, vehicle.id, forward, right, brake, handBrake) != 0;
}
inline bool SetGear(Entity vehicle, int gear) {
    const RmVehicleApi* t = detail::Get();
    return t && t->setGear(Api()->ctx, vehicle.id, gear) != 0;
}
inline bool SetFlight(Entity vehicle, float throttle, float pitch, float roll, float yaw) {
    const RmVehicleApi* t = detail::Get();
    return t && t->setFlight(Api()->ctx, vehicle.id, throttle, pitch, roll, yaw) != 0;
}
inline bool Board(Entity vehicle, Entity rider) {
    const RmVehicleApi* t = detail::Get();
    return t && t->board(Api()->ctx, vehicle.id, rider.id) != 0;
}
inline bool Leave(Entity vehicle) {
    const RmVehicleApi* t = detail::Get();
    return t && t->leave(Api()->ctx, vehicle.id) != 0;
}
inline Entity RidingIn(Entity rider) {
    const RmVehicleApi* t = detail::Get();
    return Entity(t ? t->ridingIn(Api()->ctx, rider.id) : 0);
}
inline Entity NearestFree(Vec3 from, float reach) {
    const RmVehicleApi* t = detail::Get();
    return Entity(t ? t->nearestFree(Api()->ctx, from.x, from.y, from.z, reach) : 0);
}
inline State GetState(Entity vehicle) {
    State s;
    const RmVehicleApi* t = detail::Get();
    RmVehicleState raw{};
    if (!t || t->state(Api()->ctx, vehicle.id, &raw) == 0) return s;
    s.speed = raw.speed;
    s.rpm = raw.rpm;
    s.gear = raw.gear;
    s.wheelsOnGround = raw.wheelsOnGround;
    s.running = raw.running != 0;
    s.kind = static_cast<Kind>(raw.kind);
    s.throttle = raw.throttle;
    s.altitude = raw.altitude;
    s.driver = Entity(raw.driver);
    return s;
}

}  // namespace Vehicle
}  // namespace rm
