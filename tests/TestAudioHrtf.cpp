// 立体音響 (HRTF) の純粋な計算 (docs/AUDIO_MIXER.md 9 章。audio/runtime/Hrtf.h) のテスト。

#include "Test.h"

#include "rm_engine/audio/runtime/Hrtf.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }

float Energy(const std::vector<float>& h) {
    float e = 0;
    for (const float v : h) e += v * v;
    return e;
}

const HrirPoint* Find(const HrirSet& s, float azimuth, float elevation) {
    for (const HrirPoint& p : s.points)
        if (p.azimuth == azimuth && p.elevation == elevation) return &p;
    return nullptr;
}

// 1 チャンネルの音を Spatializer に通して、左右の (最初の大きな値の場所・力) を測る。
struct EarFacts {
    int first[2] = {-1, -1};
    float energy[2] = {0, 0};
};
EarFacts Listen(Spatializer& sp, const std::vector<float>& in) {
    std::vector<float> out(in.size() * 2);
    sp.Process(in.data(), static_cast<int>(in.size()), out.data());
    EarFacts f;
    float peak[2] = {0, 0};
    for (size_t i = 0; i < in.size(); ++i)
        for (int e = 0; e < 2; ++e) peak[e] = std::max(peak[e], std::abs(out[2 * i + static_cast<size_t>(e)]));
    for (size_t i = 0; i < in.size(); ++i)
        for (int e = 0; e < 2; ++e) {
            const float v = out[2 * i + static_cast<size_t>(e)];
            f.energy[e] += v * v;
            if (f.first[e] < 0 && std::abs(v) >= 0.3f * peak[e] && peak[e] > 0) f.first[e] = static_cast<int>(i);
        }
    return f;
}

}  // namespace

RM_TEST(AudioHrtf_KemarCoversTheWholeSphere) {
    const auto set = KemarHrirSet();
    CHECK(set->sampleRate == 44100);
    CHECK(set->length == 128);
    CHECK(set->points.size() == 710u);  // (測った 710 方向: 0..180 度の 368 を左右に裏返して)
    CHECK(set->rings.size() == 14u);    // 仰角 -40 .. 90 の 10 度ごと
    CHECK(set->rings.front().elevation == -40.f);
    CHECK(set->rings.back().elevation == 90.f);
    CHECK(set->rings.back().points.size() == 1u);
    CHECK(set->maxDelay > 20 && set->maxDelay < 80);
    // 全方向の平均の力が 1
    double power = 0;
    for (const HrirPoint& p : set->points) power += Energy(p.ir[0]) + Energy(p.ir[1]);
    CHECK(Near(static_cast<float>(power / set->points.size()), 1.f, 1e-3f));
}

RM_TEST(AudioHrtf_RightIsLouderAndEarlierInTheRightEar) {
    const auto set = KemarHrirSet();
    const HrirPoint* right = Find(*set, 90, 0);
    const HrirPoint* left = Find(*set, 270, 0);
    const HrirPoint* front = Find(*set, 0, 0);
    CHECK(right && left && front);
    if (!right || !left || !front) return;
    CHECK(Energy(right->ir[1]) > 4 * Energy(right->ir[0]));
    CHECK(right->delay[1] + 10 < right->delay[0]);  // 右耳に先に届く (約 0.6 ms)
    // 左は右の裏返し
    CHECK(Near(Energy(left->ir[0]), Energy(right->ir[1]), 1e-5f));
    CHECK(Near(left->delay[0], right->delay[1]));
    // 前は左右同じ
    CHECK(Near(Energy(front->ir[0]), Energy(front->ir[1]), 1e-5f));
    CHECK(Near(front->delay[0], front->delay[1]));
}

RM_TEST(AudioHrtf_LookupMatchesMeasuredPointsAndBlendsBetween) {
    const auto set = KemarHrirSet();
    Hrir h;
    // 測った点ちょうど: その点
    HrirAt(*set, 90, 0, h);
    const HrirPoint* right = Find(*set, 90, 0);
    CHECK(right != nullptr);
    if (!right) return;
    CHECK(h.ir[0].size() == 128u);
    CHECK(Near(h.delay[0], right->delay[0]) && Near(h.delay[1], right->delay[1]));
    CHECK(Near(h.ir[1][10], right->ir[1][10], 1e-6f));
    // -90 は 270 と同じ
    Hrir l;
    HrirAt(*set, -90, 0, l);
    CHECK(Near(l.delay[0], right->delay[1]));
    // 方位の間 (0 度の輪は 5 度ごと): 遅れは両隣の間
    const HrirPoint* a = Find(*set, 30, 0);
    const HrirPoint* b = Find(*set, 35, 0);
    CHECK(a && b);
    if (!a || !b) return;
    Hrir mid;
    HrirAt(*set, 32.5f, 0, mid);
    CHECK(Near(mid.delay[0], (a->delay[0] + b->delay[0]) / 2, 1e-3f));
    // 仰角の間 (0 と 10 の輪の間)
    Hrir up;
    HrirAt(*set, 0, 5, up);
    const HrirPoint* f0 = Find(*set, 0, 0);
    const HrirPoint* f10 = Find(*set, 0, 10);
    CHECK(f0 && f10);
    if (f0 && f10) CHECK(Near(up.ir[0][5], (f0->ir[0][5] + f10->ir[0][5]) / 2, 1e-5f));
    // 一番下より下: 一番下の輪。真上はどの方位でも 1 点
    Hrir low, low40;
    HrirAt(*set, 0, -80, low);
    HrirAt(*set, 0, -40, low40);
    CHECK(Near(low.ir[0][4], low40.ir[0][4], 1e-6f));
    Hrir top1, top2;
    HrirAt(*set, 10, 90, top1);
    HrirAt(*set, 200, 90, top2);
    CHECK(Near(top1.ir[1][6], top2.ir[1][6], 1e-6f));
    // 360 をまたぐ (355 と 0 の間)
    Hrir wrap;
    HrirAt(*set, 357.5f, 0, wrap);
    const HrirPoint* p355 = Find(*set, 355, 0);
    CHECK(p355 != nullptr);
    if (p355) CHECK(Near(wrap.delay[1], (p355->delay[1] + f0->delay[1]) / 2, 1e-3f));
}

RM_TEST(AudioHrtf_ResampleKeepsTheResponse) {
    const auto base = KemarHrirSet();
    const auto at48 = KemarHrirSetAt(48000);
    CHECK(at48->sampleRate == 48000);
    CHECK(at48->length == 140);  // ceil(128 × 48000 / 44100)
    CHECK(at48->points.size() == base->points.size());
    CHECK(KemarHrirSetAt(48000) == at48);    // (1 回だけ作る)
    CHECK(KemarHrirSetAt(44100) == base);
    const HrirPoint* a = Find(*base, 90, 0);
    const HrirPoint* b = Find(*at48, 90, 0);
    CHECK(a && b);
    if (!a || !b) return;
    CHECK(Near(b->delay[0], a->delay[0] * 48000.f / 44100.f));
    // 低い音 (直流) の大きさは同じ: 応答の和
    float sa = 0, sb = 0;
    for (const float v : a->ir[1]) sa += v;
    for (const float v : b->ir[1]) sb += v;
    CHECK(Near(sa, sb, 0.02f * std::abs(sa) + 1e-3f));
    // 下げる (22050): 長さは半分ほど
    const HrirSet low = ResampleHrirSet(*base, 22050);
    CHECK(low.length == 64);
    CHECK(Near(low.maxDelay, base->maxDelay / 2, 0.01f));
}

RM_TEST(AudioHrtf_DirectionOfFollowsTheListener) {
    const Vec3 o{0, 0, 0}, fwd{0, 0, 1}, up{0, 1, 0};
    CHECK(Near(DirectionOf(o, fwd, up, {1, 0, 0}).azimuth, 90));
    CHECK(Near(DirectionOf(o, fwd, up, {-1, 0, 0}).azimuth, -90));
    CHECK(Near(std::abs(DirectionOf(o, fwd, up, {0, 0, -3}).azimuth), 180));
    CHECK(Near(DirectionOf(o, fwd, up, {0, 0, -3}).distance, 3));
    CHECK(Near(DirectionOf(o, fwd, up, {0, 5, 0}).elevation, 90));
    CHECK(Near(DirectionOf(o, fwd, up, {0, 1, 1}).elevation, 45));
    // 右を向いた聞く人: 世界の前 (+Z) は左に
    CHECK(Near(DirectionOf(o, {1, 0, 0}, up, {0, 0, 1}).azimuth, -90));
    // 場所ずれ・長さ 1 でない向き・おかしな向き
    CHECK(Near(DirectionOf({10, 0, 0}, {0, 0, 2}, {0, 3, 0}, {11, 0, 0}).azimuth, 90));
    const Direction same = DirectionOf(o, fwd, up, o);
    CHECK(same.azimuth == 0 && same.elevation == 0 && same.distance == 0);
    const Direction bad = DirectionOf(o, {0, 0, 0}, {0, 0, 0}, {1, 0, 0});
    CHECK(Near(bad.azimuth, 90));
    CHECK(std::isfinite(DirectionOf(o, {0, 1, 0}, {0, 1, 0}, {1, 0, 0}).azimuth));
}

RM_TEST(AudioHrtf_PanIsEqualPower) {
    for (const float az : {-180.f, -90.f, -30.f, 0.f, 45.f, 90.f, 135.f}) {
        const PanGains g = PanOf({az, 0, 1});
        CHECK(Near(g.left * g.left + g.right * g.right, 1));
    }
    CHECK(Near(PanOf({90, 0, 1}).right, 1) && Near(PanOf({90, 0, 1}).left, 0));
    CHECK(Near(PanOf({-90, 0, 1}).left, 1));
    CHECK(Near(PanOf({0, 0, 1}).left, 0.70710678f));
    CHECK(Near(PanOf({180, 0, 1}).left, 0.70710678f));
    CHECK(Near(PanOf({90, 90, 1}).left, 0.70710678f));  // 真上は真ん中
}

RM_TEST(AudioHrtf_SpatializerPutsSoundOnTheRight) {
    Spatializer sp;
    sp.Prepare(KemarHrirSetAt(48000), 48000);
    sp.SetTarget({90, 0, 1}, true);
    std::vector<float> click(2000, 0.f);
    click[500] = 1.f;
    const EarFacts f = Listen(sp, click);
    CHECK(sp.HrtfMix() == 1.f);  // (Reset の後: すぐ目標)
    CHECK(f.energy[1] > 4 * f.energy[0]);
    CHECK(f.first[1] >= 0 && f.first[0] > f.first[1] + 15);  // 左耳には遅れて (約 0.6 ms = 29 サンプル) 届く
    // 左
    Spatializer sl;
    sl.Prepare(KemarHrirSetAt(48000), 48000);
    sl.SetTarget({-90, 0, 1}, true);
    const EarFacts g = Listen(sl, click);
    CHECK(g.energy[0] > 4 * g.energy[1]);
    CHECK(Near(g.energy[0], f.energy[1], 1e-3f * f.energy[1] + 1e-6f));
}

RM_TEST(AudioHrtf_SpatializerPansWhenOffAndSwitchesSmoothly) {
    Spatializer sp;
    sp.Prepare(KemarHrirSetAt(48000), 48000);
    sp.SetTarget({90, 0, 1}, false);
    std::vector<float> ones(1000, 1.f), out(2000);
    sp.Process(ones.data(), 1000, out.data());
    CHECK(sp.HrtfMix() == 0.f);
    CHECK(Near(out[2 * 999], 0) && Near(out[2 * 999 + 1], 1));  // 真右: 右だけ
    // 切り替え: 50 ms (2400 フレーム) で HRTF へ。途中は間
    sp.SetTarget({90, 0, 1}, true);
    sp.Process(ones.data(), 1000, out.data());
    CHECK(sp.HrtfMix() > 0.3f && sp.HrtfMix() < 0.5f);
    std::vector<float> more(3000, 1.f), out2(6000);
    sp.Process(more.data(), 3000, out2.data());
    CHECK(sp.HrtfMix() == 1.f);
    // set が無い: いつも左右
    Spatializer none;
    none.Prepare(nullptr, 48000);
    none.SetTarget({-90, 0, 1}, true);
    none.Process(ones.data(), 1000, out.data());
    CHECK(none.HrtfMix() == 0.f);
    CHECK(Near(out[0], 1) && Near(out[1], 0));
    // レートの違う set: 使わない
    Spatializer wrong;
    wrong.Prepare(KemarHrirSet(), 48000);
    wrong.SetTarget({0, 0, 1}, true);
    wrong.Process(ones.data(), 100, out.data());
    CHECK(wrong.HrtfMix() == 0.f);
}

RM_TEST(AudioHrtf_TurningCrossfadesWithoutJumps) {
    // 回り続ける音 (塊ごとに 30 度) でも、出てくる音に大きな跳びが無い (応答の混ぜ替え)。
    Spatializer sp;
    sp.Prepare(KemarHrirSetAt(48000), 48000);
    constexpr int kN = Spatializer::kChunk;
    std::vector<float> sine(kN), out(2 * kN);
    float prev[2] = {0, 0};
    float worst = 0;
    double phase = 0;
    for (int block = 0; block < 60; ++block) {
        for (float& v : sine) {
            v = static_cast<float>(0.5 * std::sin(phase));
            phase += 2 * 3.14159265358979 * 220 / 48000;
        }
        sp.SetTarget({block * 30.f, (block % 5) * 10.f - 20.f, 1}, true);
        sp.Process(sine.data(), kN, out.data());
        for (int i = 0; i < kN; ++i)
            for (int e = 0; e < 2; ++e) {
                const float v = out[2 * static_cast<size_t>(i) + static_cast<size_t>(e)];
                CHECK(std::isfinite(v));
                if (block > 0 || i > 0) worst = std::max(worst, std::abs(v - prev[e]));
                prev[e] = v;
            }
        if (block > 0) CHECK(sp.Current().azimuth == block * 30.f);
    }
    CHECK(worst < 0.15f);  // (220 Hz・0.5 の正弦の 1 サンプルの変化は 0.015 ほど。応答で何倍かになっても跳びにはならない)
    // 壊れた入力: 黙る
    std::vector<float> bad(10, std::nanf("")), o(20);
    sp.Process(bad.data(), 10, o.data());
    for (const float v : o) CHECK(std::isfinite(v));
}

RM_TEST(AudioHrtf_ChooseKeepsTheLoudestAndPrefersCurrent) {
    const std::vector<HrtfCandidate> c = {{0.5f, false}, {0.9f, false}, {0.1f, false}, {0.f, false}, {0.45f, true}};
    bool chosen[5] = {};
    ChooseHrtf(c, 2, chosen);
    CHECK(chosen[1] && chosen[4] && !chosen[0] && !chosen[2] && !chosen[3]);  // 0.45 × 1.25 > 0.5
    ChooseHrtf(c, 10, chosen);
    CHECK(chosen[0] && chosen[1] && chosen[2] && !chosen[3] && chosen[4]);  // 大きさ 0 は選ばない
    ChooseHrtf(c, 0, chosen);
    CHECK(!chosen[0] && !chosen[1]);
}

RM_TEST(AudioHrtf_WantedDependsOnModeAndDevice) {
    CHECK(HrtfWanted(HrtfMode::Auto, true, 2));
    CHECK(!HrtfWanted(HrtfMode::Auto, false, 2));
    CHECK(!HrtfWanted(HrtfMode::Auto, true, 6));
    CHECK(HrtfWanted(HrtfMode::On, false, 2));
    CHECK(!HrtfWanted(HrtfMode::On, false, 8));
    CHECK(!HrtfWanted(HrtfMode::Off, true, 2));
}
