#include "rm_engine/audio/runtime/Hrtf.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numeric>

#include <immintrin.h>

namespace rm::audio {

namespace {

#include "rm_engine/audio/runtime/third_party/KemarHrtf.inc"

constexpr double kPi = 3.14159265358979323846;
constexpr float kDeg = static_cast<float>(180.0 / kPi);

float Finite(float v, float fallback = 0.f) { return std::isfinite(v) ? v : fallback; }

float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Scale(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
bool Unit(Vec3& v) {
    const float n = std::sqrt(Dot(v, v));
    if (!(n > 1e-6f) || !std::isfinite(n)) return false;
    v = Scale(v, 1.f / n);
    return true;
}

// 方位を 0..360 に。
float Wrap360(float a) {
    a = std::fmod(Finite(a), 360.f);
    return a < 0 ? a + 360.f : a;
}
// 2 つの方位の差 (0..180)。
float AzimuthGap(float a, float b) {
    const float d = std::fabs(Wrap360(a) - Wrap360(b));
    return d > 180.f ? 360.f - d : d;
}

// 始まり: 一番大きい値の kOnsetFraction 倍を初めて超える所。
constexpr float kOnsetFraction = 0.15f;
constexpr int kOnsetMargin = 2;  // 始まりの前に残す数 (揃えた応答の頭)

int Onset(const std::vector<float>& h) {
    float peak = 0;
    for (const float v : h) peak = std::max(peak, std::fabs(v));
    if (!(peak > 0)) return 0;
    for (size_t i = 0; i < h.size(); ++i)
        if (std::fabs(h[i]) >= kOnsetFraction * peak) return static_cast<int>(i);
    return 0;
}

HrirSet MakeKemar() {
    HrirSet s;
    s.sampleRate = kKemarRate;
    s.length = kKemarLength;
    const auto add = [&](float azimuth, float elevation, const short* left, const short* right) {
        HrirPoint p;
        p.azimuth = Wrap360(azimuth);
        p.elevation = elevation;
        const short* ears[2] = {left, right};
        for (int e = 0; e < 2; ++e) {
            std::vector<float> h(kKemarLength);
            for (int i = 0; i < kKemarLength; ++i) h[static_cast<size_t>(i)] = ears[e][i] / 32768.f;
            const int shift = std::max(0, Onset(h) - kOnsetMargin);
            p.ir[static_cast<size_t>(e)].assign(kKemarLength, 0.f);
            for (int i = 0; i + shift < kKemarLength; ++i) p.ir[static_cast<size_t>(e)][static_cast<size_t>(i)] = h[static_cast<size_t>(i + shift)];
            p.delay[static_cast<size_t>(e)] = static_cast<float>(shift);
        }
        s.points.push_back(std::move(p));
    };
    for (int i = 0; i < kKemarCount; ++i) {
        const short* row = kKemar[i];
        const auto elevation = static_cast<float>(row[0]);
        const auto azimuth = static_cast<float>(row[1]);
        const short* left = row + 2;
        const short* right = row + 2 + kKemarLength;
        add(azimuth, elevation, left, right);
        // 左右は同じ形の頭: 方位 a の左耳 = 方位 360 - a の右耳 (0 度と 180 度は自分自身)。
        if (row[1] > 0 && row[1] < 180) add(360.f - azimuth, elevation, right, left);
    }
    // 全部に共通の遅れを抜く (聞こえ始めを早く)。
    float least = 1e9f;
    for (const HrirPoint& p : s.points) least = std::min({least, p.delay[0], p.delay[1]});
    for (HrirPoint& p : s.points)
        for (float& d : p.delay) d -= least;
    // 全方向の平均の力 (左 + 右の 2 乗の和) を 1 に (左右に振る PanOf の left² + right² = 1 と同じ大きさ)。
    double power = 0;
    for (const HrirPoint& p : s.points)
        for (const auto& h : p.ir)
            for (const float v : h) power += static_cast<double>(v) * v;
    if (power > 0) {
        const auto k = static_cast<float>(1.0 / std::sqrt(power / static_cast<double>(s.points.size())));
        for (HrirPoint& p : s.points)
            for (auto& h : p.ir)
                for (float& v : h) v *= k;
    }
    BuildRings(s);
    return s;
}

double Sinc(double x) {
    if (std::fabs(x) < 1e-9) return 1.0;
    return std::sin(kPi * x) / (kPi * x);
}
// Blackman の窓 (|u| <= 1)。
double Blackman(double u) {
    if (std::fabs(u) >= 1.0) return 0.0;
    return 0.42 + 0.5 * std::cos(kPi * u) + 0.08 * std::cos(2 * kPi * u);
}

// 輪の中の方位の両隣と重み (輪の点は方位の順)。点 1 つ: その点だけ。
void RingWeights(const HrirSet& set, const HrirSet::Ring& ring, float azimuth, int& a, int& b, float& tb) {
    const std::vector<int>& ids = ring.points;
    a = b = ids.front();
    tb = 0;
    if (ids.size() == 1) return;
    const size_t n = ids.size();
    size_t hi = 0;  // 方位が azimuth より大きい最初の点
    while (hi < n && set.points[static_cast<size_t>(ids[hi])].azimuth <= azimuth) ++hi;
    const size_t lo = (hi + n - 1) % n;
    const size_t up = hi % n;
    a = ids[lo];
    b = ids[up];
    float az0 = set.points[static_cast<size_t>(a)].azimuth;
    float az1 = set.points[static_cast<size_t>(b)].azimuth;
    float x = azimuth;
    if (az1 <= az0) az1 += 360.f;  // (360 をまたぐ)
    if (x < az0) x += 360.f;
    const float span = az1 - az0;
    tb = span > 0 ? std::clamp((x - az0) / span, 0.f, 1.f) : 0.f;
}

void AddPoint(const HrirPoint& p, float w, Hrir& out) {
    if (!(w > 0)) return;
    for (size_t e = 0; e < 2; ++e) {
        out.delay[e] += w * p.delay[e];
        std::vector<float>& to = out.ir[e];
        const std::vector<float>& from = p.ir[e];
        const size_t n = std::min(to.size(), from.size());
        for (size_t i = 0; i < n; ++i) to[i] += w * from[i];
    }
}

}  // namespace

bool HrtfWanted(HrtfMode mode, bool headphones, int outChannels) {
    switch (mode) {
        case HrtfMode::Off: return false;
        case HrtfMode::On: return outChannels == 2;
        case HrtfMode::Auto: return outChannels == 2 && headphones;
    }
    return false;
}

Direction DirectionOf(Vec3 listenerPos, Vec3 forward, Vec3 up, Vec3 source) {
    Vec3 f = forward;
    if (!Unit(f)) f = {0, 0, 1};
    Vec3 u = Sub(up, Scale(f, Dot(up, f)));  // (前に直交させる)
    if (!Unit(u)) {
        u = Sub(Vec3{0, 1, 0}, Scale(f, f.y));
        if (!Unit(u)) u = Sub(Vec3{0, 0, -1}, Scale(f, -f.z));  // (前が真上 / 真下)
        if (!Unit(u)) u = {0, 1, 0};
    }
    const Vec3 r = Cross(u, f);
    const Vec3 d = Sub(source, listenerPos);
    const float x = Dot(d, r), y = Dot(d, u), z = Dot(d, f);
    Direction out;
    out.distance = Finite(std::sqrt(x * x + y * y + z * z));
    if (!(out.distance > 1e-6f)) return {0, 0, 0};
    out.azimuth = Finite(std::atan2(x, z) * kDeg);
    out.elevation = Finite(std::atan2(y, std::sqrt(x * x + z * z)) * kDeg);
    return out;
}

PanGains PanOf(Direction d) {
    const float az = Finite(d.azimuth) / kDeg;
    const float el = Finite(d.elevation) / kDeg;
    const float p = std::clamp(std::sin(az) * std::cos(el), -1.f, 1.f);
    const auto angle = static_cast<float>((p + 1.f) * kPi / 4.0);
    return {std::cos(angle), std::sin(angle)};
}

void BuildRings(HrirSet& set) {
    set.rings.clear();
    set.maxDelay = 0;
    std::vector<int> order(set.points.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const HrirPoint& pa = set.points[static_cast<size_t>(a)];
        const HrirPoint& pb = set.points[static_cast<size_t>(b)];
        if (pa.elevation != pb.elevation) return pa.elevation < pb.elevation;
        return pa.azimuth < pb.azimuth;
    });
    for (const int i : order) {
        const HrirPoint& p = set.points[static_cast<size_t>(i)];
        if (set.rings.empty() || set.rings.back().elevation != p.elevation) set.rings.push_back({p.elevation, {}});
        set.rings.back().points.push_back(i);
        set.maxDelay = std::max({set.maxDelay, p.delay[0], p.delay[1]});
    }
}

std::shared_ptr<const HrirSet> KemarHrirSet() {
    static const std::shared_ptr<const HrirSet> set = std::make_shared<const HrirSet>(MakeKemar());
    return set;
}

std::shared_ptr<const HrirSet> KemarHrirSetAt(int sampleRate) {
    const std::shared_ptr<const HrirSet> base = KemarHrirSet();
    if (sampleRate <= 0 || sampleRate == base->sampleRate) return base;
    static std::mutex m;
    static std::map<int, std::shared_ptr<const HrirSet>> made;
    std::lock_guard lock(m);
    std::shared_ptr<const HrirSet>& slot = made[sampleRate];
    if (!slot) slot = std::make_shared<const HrirSet>(ResampleHrirSet(*base, sampleRate));
    return slot;
}

HrirSet ResampleHrirSet(const HrirSet& set, int sampleRate) {
    if (sampleRate <= 0 || set.sampleRate <= 0 || sampleRate == set.sampleRate || set.length <= 0) return set;
    const double r = static_cast<double>(sampleRate) / set.sampleRate;  // 新しい 1 サンプル = 元の 1 / r サンプル
    const double c = std::min(1.0, r);                                   // 切る所 (元のナイキストに対する割合)
    constexpr double kHalf = 16;                                         // 窓の片側の山の数
    HrirSet out;
    out.sampleRate = sampleRate;
    out.length = static_cast<int>(std::ceil(set.length * r));
    out.points.reserve(set.points.size());
    const double reach = kHalf / c;
    for (const HrirPoint& p : set.points) {
        HrirPoint q;
        q.azimuth = p.azimuth;
        q.elevation = p.elevation;
        for (size_t e = 0; e < 2; ++e) {
            q.delay[e] = static_cast<float>(p.delay[e] * r);
            const std::vector<float>& x = p.ir[e];
            std::vector<float>& y = q.ir[e];
            y.assign(static_cast<size_t>(out.length), 0.f);
            for (int m = 0; m < out.length; ++m) {
                const double t = m / r;
                const int n0 = std::max(0, static_cast<int>(std::floor(t - reach)));
                const int n1 = std::min(static_cast<int>(x.size()) - 1, static_cast<int>(std::ceil(t + reach)));
                double sum = 0;
                for (int n = n0; n <= n1; ++n) {
                    const double arg = t - n;
                    sum += x[static_cast<size_t>(n)] * c * Sinc(c * arg) * Blackman(arg * c / kHalf);
                }
                y[static_cast<size_t>(m)] = static_cast<float>(sum / r);
            }
        }
        out.points.push_back(std::move(q));
    }
    BuildRings(out);
    return out;
}

void HrirAt(const HrirSet& set, float azimuth, float elevation, Hrir& out) {
    const auto len = static_cast<size_t>(std::max(0, set.length));
    for (auto& h : out.ir) {
        if (h.size() != len) h.assign(len, 0.f);
        else std::fill(h.begin(), h.end(), 0.f);
    }
    out.delay = {0, 0};
    if (set.rings.empty()) return;
    const float az = Wrap360(azimuth);
    const float el = std::clamp(Finite(elevation), -90.f, 90.f);
    // 上下の輪
    size_t hi = 0;
    while (hi < set.rings.size() && set.rings[hi].elevation < el) ++hi;
    size_t lo = hi;
    float th = 0;  // 上の輪の重み
    if (hi >= set.rings.size()) {
        lo = hi = set.rings.size() - 1;
    } else if (hi > 0 && set.rings[hi].elevation > el) {
        lo = hi - 1;
        const float span = set.rings[hi].elevation - set.rings[lo].elevation;
        th = span > 0 ? (el - set.rings[lo].elevation) / span : 1.f;
    } else {
        lo = hi;  // (ちょうどその輪・一番下より下)
    }
    const auto ring = [&](size_t i, float w) {
        if (!(w > 0)) return;
        int a = 0, b = 0;
        float tb = 0;
        RingWeights(set, set.rings[i], az, a, b, tb);
        AddPoint(set.points[static_cast<size_t>(a)], w * (1.f - tb), out);
        if (b != a) AddPoint(set.points[static_cast<size_t>(b)], w * tb, out);
        else AddPoint(set.points[static_cast<size_t>(a)], w * tb, out);
    };
    ring(lo, 1.f - th);
    if (hi != lo) ring(hi, th);
}

// --- Spatializer ---------------------------------------------------------------------------------

void Spatializer::Prepare(std::shared_ptr<const HrirSet> set, int sampleRate) {
    set_ = (set && set->sampleRate == sampleRate && set->length > 0 && !set->rings.empty()) ? std::move(set) : nullptr;
    rate_ = sampleRate;
    const int len = set_ ? set_->length : 1;
    const int lenPad = (len + 3) & ~3;
    const int maxDelay = set_ ? static_cast<int>(std::ceil(set_->maxDelay)) : 0;
    hist_ = len + maxDelay + 2;
    work_.assign(static_cast<size_t>(hist_ + kChunk + 1), 0.f);
    z_.assign(static_cast<size_t>(kChunk + lenPad), 0.f);
    for (int e = 0; e < 2; ++e) {
        a_[e].assign(kChunk, 0.f);
        b_[e].assign(kChunk, 0.f);
        cur_.ir[static_cast<size_t>(e)].assign(static_cast<size_t>(len), 0.f);
        next_.ir[static_cast<size_t>(e)].assign(static_cast<size_t>(len), 0.f);
    }
    rev_.assign(static_cast<size_t>(lenPad), 0.f);
    Reset();
}

void Spatializer::SetTarget(Direction d, bool hrtf) {
    azimuth_.store(Finite(d.azimuth), std::memory_order_relaxed);
    elevation_.store(Finite(d.elevation), std::memory_order_relaxed);
    hrtf_.store(hrtf, std::memory_order_relaxed);
}

void Spatializer::Reset() {
    std::fill(work_.begin(), work_.end(), 0.f);
    haveCur_ = false;
    panKnown_ = false;
    mix_ = 0;
    curDir_ = {};
}

void Spatializer::Render(const Hrir& h, int n, float* outL, float* outR) {
    const int len = set_->length;
    const int lenPad = static_cast<int>(rev_.size());
    const float maxDelay = std::ceil(set_->maxDelay);
    float* outs[2] = {outL, outR};
    for (size_t e = 0; e < 2; ++e) {
        // 遅らせた音: z[j] = x(j - (len - 1) - delay)  (j = 0 .. n + len - 2)
        const float d = std::clamp(h.delay[e], 0.f, maxDelay);
        const auto whole = static_cast<int>(std::floor(d));
        const float frac = d - static_cast<float>(whole);
        const float* w = work_.data() + hist_ - (len - 1) - whole;  // w[j] = x(j - (len-1) - whole)
        for (int j = 0; j < n + len - 1; ++j) z_[static_cast<size_t>(j)] = w[j] + (w[j - 1] - w[j]) * frac;
        // 畳み込み: out[i] = Σ ir[k] z[i + len-1 - k] = Σ rev[k] z[i + k]  (rev = ir を逆に。lenPad まで 0)
        const std::vector<float>& ir = h.ir[e];
        for (int k = 0; k < len; ++k) rev_[static_cast<size_t>(k)] = ir[static_cast<size_t>(len - 1 - k)];
        const float* rev = rev_.data();
        float* out = outs[e];
        for (int i = 0; i < n; ++i) {
            const float* zp = z_.data() + i;
            __m128 s = _mm_setzero_ps();
            for (int k = 0; k < lenPad; k += 4) s = _mm_add_ps(s, _mm_mul_ps(_mm_loadu_ps(rev + k), _mm_loadu_ps(zp + k)));
            s = _mm_add_ps(s, _mm_movehl_ps(s, s));
            s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 1));
            out[i] = _mm_cvtss_f32(s);
        }
    }
}

void Spatializer::Process(const float* mono, int frames, float* stereo) {
    if (frames <= 0 || !mono || !stereo) return;
    if (work_.empty()) Prepare(nullptr, rate_ > 0 ? rate_ : 48000);
    const float step = rate_ > 0 ? 1.f / (kSwitchSeconds * static_cast<float>(rate_)) : 1.f;
    for (int off = 0; off < frames; off += kChunk) {
        const int n = std::min(kChunk, frames - off);
        float* x = work_.data() + hist_;
        for (int i = 0; i < n; ++i) x[i] = Finite(mono[off + i]);
        const Direction d{azimuth_.load(std::memory_order_relaxed), elevation_.load(std::memory_order_relaxed), 0};
        const bool want = set_ && hrtf_.load(std::memory_order_relaxed);
        const float targetMix = want ? 1.f : 0.f;
        const PanGains targetPan = PanOf(d);
        if (!panKnown_) {  // (Reset の後: 今の目標からすぐ)
            pan_ = targetPan;
            mix_ = targetMix;
            panKnown_ = true;
        }
        const bool needHrtf = set_ && (mix_ > 0 || targetMix > 0);
        if (needHrtf) {
            bool turned = false;
            if (!haveCur_) {
                HrirAt(*set_, d.azimuth, d.elevation, cur_);
                curDir_ = d;
                haveCur_ = true;
            } else if (AzimuthGap(d.azimuth, curDir_.azimuth) > kTurnDegrees || std::fabs(d.elevation - curDir_.elevation) > kTurnDegrees) {
                HrirAt(*set_, d.azimuth, d.elevation, next_);
                turned = true;
            }
            Render(cur_, n, a_[0].data(), a_[1].data());
            if (turned) {
                Render(next_, n, b_[0].data(), b_[1].data());
                for (int e = 0; e < 2; ++e)
                    for (int i = 0; i < n; ++i) {
                        const float t = static_cast<float>(i + 1) / static_cast<float>(n);
                        a_[e][static_cast<size_t>(i)] += (b_[e][static_cast<size_t>(i)] - a_[e][static_cast<size_t>(i)]) * t;
                    }
                std::swap(cur_, next_);
                curDir_ = d;
            }
        } else {
            haveCur_ = false;
        }
        float* out = stereo + static_cast<size_t>(off) * 2;
        for (int i = 0; i < n; ++i) {
            const float t = static_cast<float>(i + 1) / static_cast<float>(n);
            const float pl = pan_.left + (targetPan.left - pan_.left) * t;
            const float pr = pan_.right + (targetPan.right - pan_.right) * t;
            mix_ = mix_ < targetMix ? std::min(targetMix, mix_ + step) : std::max(targetMix, mix_ - step);
            const float dry = 1.f - mix_;
            float l = dry * pl * x[i], r = dry * pr * x[i];
            if (needHrtf) {
                l += mix_ * a_[0][static_cast<size_t>(i)];
                r += mix_ * a_[1][static_cast<size_t>(i)];
            }
            out[2 * i] = Finite(l);
            out[2 * i + 1] = Finite(r);
        }
        pan_ = targetPan;
        // 前の音を残す: 塊の終わりの hist_ 個を頭へ。
        std::copy(work_.begin() + n, work_.begin() + n + hist_, work_.begin());
    }
}

// --- 選ぶ ----------------------------------------------------------------------------------------

void ChooseHrtf(std::span<const HrtfCandidate> candidates, int cap, std::span<bool> chosen) {
    std::fill(chosen.begin(), chosen.end(), false);
    const size_t n = std::min(candidates.size(), chosen.size());
    if (cap <= 0 || n == 0) return;
    std::vector<size_t> order;
    order.reserve(n);
    for (size_t i = 0; i < n; ++i)
        if (Finite(candidates[i].loudness) > 0) order.push_back(i);
    const auto key = [&](size_t i) { return candidates[i].loudness * (candidates[i].current ? kHrtfKeep : 1.f); };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return key(a) > key(b); });
    for (size_t k = 0; k < order.size() && k < static_cast<size_t>(cap); ++k) chosen[order[k]] = true;
}

}  // namespace rm::audio
