// 音の段階 ③ (立体音響) のエディターの純粋な計算のテスト (docs/AUDIO_MIXER.md 9 章「エディター」):
//   立体音響の試し聞きの円 (点 ↔ 方位と距離)・上下のつまみ (仰角 ↔ 位置)・音の場所 (plugins/rm_engine/audio/editor/HrtfPad.h)。
//   音の場所は、エンジンの向きの式 (Hrtf.h の DirectionOf) で読み直すと同じ向きになること。

#include "Test.h"

#include "rm_engine/audio/editor/HrtfPad.h"
#include "rm_engine/audio/runtime/Hrtf.h"

#include <cmath>
#include <limits>

using namespace rm;
using namespace rm::audio;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 方位の差 (-180 と 180 は同じ)。
float AzimuthGap(float a, float b) {
    float d = std::fmod(std::fabs(a - b), 360.f);
    return d > 180.f ? 360.f - d : d;
}

}  // namespace

RM_TEST(HrtfPad_PointToDirection) {
    // 上 = 前、右 = 右、下 = 後ろ、左 = 左。距離は中心からの長さ × 縁の距離。
    PadDirection d = PadToDirection({0, 0.5f});
    CHECK(Near(d.azimuth, 0) && Near(d.distance, 0.5f * kPadMaxDistance));
    d = PadToDirection({1, 0});
    CHECK(Near(d.azimuth, 90) && Near(d.distance, kPadMaxDistance));
    d = PadToDirection({-0.3f, 0});
    CHECK(Near(d.azimuth, -90) && Near(d.distance, 0.3f * kPadMaxDistance));
    d = PadToDirection({0, -1});
    CHECK(Near(std::fabs(d.azimuth), 180));
    d = PadToDirection({0.5f, 0.5f});
    CHECK(Near(d.azimuth, 45));
    d = PadToDirection({-0.5f, -0.5f});
    CHECK(Near(d.azimuth, -135));
}

RM_TEST(HrtfPad_ClampsDistanceAndCenter) {
    // 円の外は縁、中心は前で一番近い距離 (頭の中から鳴る音は作らない)。
    PadDirection d = PadToDirection({3, 4});
    CHECK(Near(d.distance, kPadMaxDistance));
    CHECK(Near(d.azimuth, std::atan2(3.f, 4.f) * 180.f / 3.14159265f));
    d = PadToDirection({0, 0});
    CHECK(Near(d.azimuth, 0) && Near(d.distance, kPadMinDistance));
    d = PadToDirection({0.001f, 0});
    CHECK(Near(d.distance, kPadMinDistance));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    d = PadToDirection({nan, nan});
    CHECK(std::isfinite(d.azimuth) && std::isfinite(d.distance));
}

RM_TEST(HrtfPad_RoundTripsDirection) {
    for (const float az : {-170.f, -90.f, -30.f, 0.f, 15.f, 90.f, 135.f, 180.f}) {
        for (const float dist : {kPadMinDistance, 1.f, 2.5f, 7.f, kPadMaxDistance}) {
            const Vec2 p = DirectionToPad(az, dist);
            CHECK(std::sqrt(p.x * p.x + p.y * p.y) <= 1.f + 1e-5f);
            const PadDirection back = PadToDirection(p);
            CHECK(AzimuthGap(back.azimuth, az) < 0.01f);
            CHECK(Near(back.distance, dist));
        }
    }
    // 範囲の外の距離は収める。方位は 360 回っても同じ。
    CHECK(Near(PadToDirection(DirectionToPad(0, 100)).distance, kPadMaxDistance));
    CHECK(Near(PadToDirection(DirectionToPad(0, 0)).distance, kPadMinDistance));
    CHECK(AzimuthGap(PadToDirection(DirectionToPad(400, 3)).azimuth, 40) < 0.01f);
    // 始めの点は前 (上)。
    const Vec2 start = DirectionToPad(0, kPadStartDistance);
    CHECK(Near(start.x, 0) && start.y > 0);
}

RM_TEST(HrtfPad_ElevationSlider) {
    CHECK(Near(ElevationToPosition(kElevationMin), 0));
    CHECK(Near(ElevationToPosition(kElevationMax), 1));
    CHECK(Near(ElevationToPosition(0), 0.5f));
    CHECK(Near(ElevationToPosition(-200), 0) && Near(ElevationToPosition(200), 1));
    CHECK(Near(PositionToElevation(0), kElevationMin));
    CHECK(Near(PositionToElevation(1), kElevationMax));
    CHECK(Near(PositionToElevation(0.5f), 0));
    CHECK(Near(PositionToElevation(-1), kElevationMin) && Near(PositionToElevation(2), kElevationMax));
    // 1 度に丸める・行き来しても同じ。
    CHECK(Near(PositionToElevation(ElevationToPosition(-40)), -40));
    CHECK(Near(PositionToElevation(ElevationToPosition(37)), 37));
    CHECK(Near(PositionToElevation(0.5f + 0.4f / 180.f), 0));
    // 測ってある一番下は、つまみの中にある。
    const float measured = ElevationToPosition(kElevationMeasuredMin);
    CHECK(measured > 0 && measured < 0.5f);
}

RM_TEST(HrtfPad_SourcePositionMatchesEngineDirection) {
    // 聞く人は原点・前 +Z・上 +Y。決まった向きの所。
    Vec3 p = PreviewSourcePosition(0, 0, 2);
    CHECK(Near(p.x, 0) && Near(p.y, 0) && Near(p.z, 2));
    p = PreviewSourcePosition(90, 0, 3);
    CHECK(Near(p.x, 3) && Near(p.y, 0) && Near(p.z, 0));
    p = PreviewSourcePosition(0, 90, 1);
    CHECK(Near(p.x, 0) && Near(p.y, 1) && Near(p.z, 0));
    p = PreviewSourcePosition(180, 0, 1);
    CHECK(Near(p.z, -1));
    // エンジンの DirectionOf で読み直すと、同じ方位・仰角・距離。
    for (const float az : {-135.f, -90.f, -20.f, 0.f, 45.f, 90.f, 160.f}) {
        for (const float el : {-80.f, -40.f, 0.f, 30.f, 75.f}) {
            const Vec3 at = PreviewSourcePosition(az, el, 4);
            const Direction d = DirectionOf({0, 0, 0}, {0, 0, 1}, {0, 1, 0}, at);
            CHECK(AzimuthGap(d.azimuth, az) < 0.05f);
            CHECK(Near(d.elevation, el, 0.05f));
            CHECK(Near(d.distance, 4, 1e-3f));
        }
    }
    // 右に置いた音は右の耳の方が大きい (左右に振る式でも)。
    const PanGains g = PanOf(DirectionOf({0, 0, 0}, {0, 0, 1}, {0, 1, 0}, PreviewSourcePosition(60, 0, 2)));
    CHECK(g.right > g.left);
}

RM_TEST(HrtfPad_AzimuthWords) {
    CHECK(AzimuthOctant(0) == 0);
    CHECK(AzimuthOctant(20) == 0 && AzimuthOctant(-20) == 0);
    CHECK(AzimuthOctant(45) == 1);
    CHECK(AzimuthOctant(90) == 2);
    CHECK(AzimuthOctant(135) == 3);
    CHECK(AzimuthOctant(180) == 4 && AzimuthOctant(-180) == 4 && AzimuthOctant(170) == 4);
    CHECK(AzimuthOctant(-135) == 5);
    CHECK(AzimuthOctant(-90) == 6);
    CHECK(AzimuthOctant(-45) == 7);
    CHECK(AzimuthOctant(std::numeric_limits<float>::quiet_NaN()) == 0);
}
