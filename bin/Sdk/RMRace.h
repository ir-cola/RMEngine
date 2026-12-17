// RMRace.h - レースの計算 (プラグイン ジャンル: レース が提供する)。チェックポイントを順に通る・周回・順位・CPU のハンドル
// とアクセル・時間の文字・スタートの数え。
//
// テンプレートのスクリプト (レースのゲーム・レースの車) がこれを使う: 同じ式は 1 か所。自分のスクリプトからも使える
// (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMRace.h"
//   rm::race::Progress p;                              // 周・次のチェックポイント
//   if (rm::race::Passed(carPos, points[p.next], 9)) rm::race::Advance(p, (int)points.size());
//   std::string t = rm::race::TimeText(83.25f);         // "1:23.25"
//
// 位置は 3D の世界の位置で、高さ (y) は見ない (上から見た x と z)。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace rm::race {

inline constexpr float kPi = 3.14159265358979323846f;

// 上から見た (x と z の) 距離。
inline float FlatDistance(Vec3 a, Vec3 b) {
    const float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// チェックポイントを通った: 中心から radius 以内 (上から見て)。
inline bool Passed(Vec3 car, Vec3 point, float radius) { return FlatDistance(car, point) <= radius; }

// 1 台の進み具合。チェックポイント 0 がゴールの線。スタートは線の手前で、周 1・次は 1 から (0 は 1 周したときに通る)。
struct Progress {
    int lap = 1;       // 今走っている周 (1 から)。laps を越えたらゴール
    int next = 1;      // 次に通るチェックポイント
    int passed = 0;    // 通ったチェックポイントの数 (順位の計算用。スタートから)
};

// 次のチェックポイントを通った。周が 1 つ終わったら true (チェックポイント 0 を通った)。
inline bool Advance(Progress& p, int count) {
    if (count <= 0) return false;
    const bool lapDone = p.next == 0;
    ++p.passed;
    p.next = (p.next + 1) % count;
    if (lapDone) ++p.lap;
    return lapDone;
}

// ゴールした (laps 周を走り終えた)。
inline bool Finished(const Progress& p, int laps) { return p.lap > laps; }

// 順位の比べ方の値: 大きいほど前。通った数 + 次までの近さ (0..1)。segment は前のチェックポイントから次までの長さ。
inline float Score(const Progress& p, float toNext, float segment) {
    const float near = segment > 0 ? std::clamp(1.0f - toNext / segment, 0.0f, 1.0f) : 0.0f;
    return static_cast<float>(p.passed) + near;
}

// 順位 (1 から): ゴールした車はゴールの時刻の早い順に前、まだの車は Score の大きい順。
struct Runner {
    bool finished = false;
    float finishTime = 0;  // ゴールした時刻 (秒)
    float score = 0;
};
inline std::vector<int> Order(const std::vector<Runner>& runners) {
    std::vector<int> order(runners.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const Runner& x = runners[static_cast<size_t>(a)];
        const Runner& y = runners[static_cast<size_t>(b)];
        if (x.finished != y.finished) return x.finished;
        if (x.finished) return x.finishTime < y.finishTime;
        return x.score > y.score;
    });
    return order;
}
// i 番の車の順位 (1 から)。
inline int Place(const std::vector<Runner>& runners, int i) {
    const std::vector<int> order = Order(runners);
    for (size_t k = 0; k < order.size(); ++k) {
        if (order[k] == i) return static_cast<int>(k) + 1;
    }
    return 0;
}

// 車の前 (forward。上から見る) から target への曲がる角度 (度。+ が右)。左手系 (x 右・z 前) で、上から見て時計回りが +。
inline float SteerDegrees(Vec3 car, Vec3 forward, Vec3 target) {
    const float fx = forward.x, fz = forward.z;
    const float tx = target.x - car.x, tz = target.z - car.z;
    if (tx * tx + tz * tz < 1e-8f || fx * fx + fz * fz < 1e-8f) return 0.0f;
    const float cross = fz * tx - fx * tz;  // 右に target があると +
    const float dot = fx * tx + fz * tz;
    return std::atan2(cross, dot) * 180.0f / kPi;
}

// CPU の操作: ハンドル (-1..1) とアクセル (0..1) とブレーキ (0..1)。
// fullLock: この角度 (度) でハンドルをいっぱいに切る。maxSpeed: これより速いとアクセルを離す。
// 大きく曲がるとき (cornerDegrees より大きい) は cornerSpeed まで落とす。
struct Drive {
    float steer = 0, accel = 0, brake = 0;
};
inline Drive CpuDrive(float angleDegrees, float speed, float maxSpeed, float fullLock = 30.0f, float cornerDegrees = 35.0f,
                      float cornerSpeed = 12.0f) {
    Drive d;
    d.steer = std::clamp(angleDegrees / std::max(fullLock, 1.0f), -1.0f, 1.0f);
    const float limit = std::fabs(angleDegrees) > cornerDegrees ? std::min(maxSpeed, cornerSpeed) : maxSpeed;
    if (speed > limit + 2.0f) {
        d.brake = 0.6f;
    } else if (speed < limit) {
        d.accel = 1.0f;
    }
    return d;
}

// CPU の目標: 次のチェックポイントに lookahead より近いと、その次を見る。横へ lane だけずらす (前のチェックポイント
// から次への向きに対して右へ。+ が右)。
inline Vec3 CpuTarget(const std::vector<Vec3>& points, int next, Vec3 car, float lookahead, float lane) {
    const int count = static_cast<int>(points.size());
    if (count == 0) return car;
    int i = ((next % count) + count) % count;
    if (FlatDistance(car, points[static_cast<size_t>(i)]) < lookahead) i = (i + 1) % count;
    const Vec3 a = points[static_cast<size_t>((i + count - 1) % count)];
    const Vec3 b = points[static_cast<size_t>(i)];
    float dx = b.x - a.x, dz = b.z - a.z;
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len < 1e-6f) return b;
    dx /= len;
    dz /= len;
    // 進む向き (dx, dz) の右は (dz, -dx) (左手系・上から見て)。
    return {b.x + dz * lane, b.y, b.z - dx * lane};
}

// 時間の文字: 「分:秒.百分の 1」(例 83.25 → "1:23.25")。負は 0。
inline std::string TimeText(float seconds) {
    if (!(seconds > 0)) seconds = 0;
    const int hundredths = static_cast<int>(std::lround(seconds * 100.0f));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d.%02d", hundredths / 6000, (hundredths / 100) % 60, hundredths % 100);
    return buf;
}

// スタートの数え: 始めてから t 秒の表示。countdown 秒 (例 3) の間は 3・2・1、その後 showGo 秒は 0 (GO)、それより後は -1 (消す)。
inline int Countdown(float t, float countdown, float showGo = 1.0f) {
    if (t < countdown) return static_cast<int>(std::ceil(countdown - t));
    if (t < countdown + showGo) return 0;
    return -1;
}

// 順位の文字 (1st / 2nd / 3rd / 4th …)。
inline std::string PlaceText(int place) {
    const char* suffix = "th";
    if (place % 100 < 11 || place % 100 > 13) {
        if (place % 10 == 1) suffix = "st";
        else if (place % 10 == 2) suffix = "nd";
        else if (place % 10 == 3) suffix = "rd";
    }
    return std::to_string(place) + suffix;
}

}  // namespace rm::race
