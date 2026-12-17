#include "rm_engine/particles/runtime/ParticleShader.h"

#include <algorithm>
#include <array>
#include <format>

namespace rm::particles {

namespace {

// 粒の標準の値 (96 バイト; 構造化バッファーは書いた通りに詰める)。
constexpr char kParticle[] = R"(struct Particle {
    float3 position;
    float age;
    float3 velocity;
    float lifetime;
    float4 color;
    float4 startColor;
    float size;
    float startSize;
    float rotation;
    float spin;
    uint seed;
    uint alive;
    uint trailHead;
    float trailTimer;
)";
constexpr uint32_t kStandardBytes = 96;

// どのモジュールも使えるもの (モジュールの上に置く)。
constexpr char kCommon[] = R"(
cbuffer EmitterCB : register(b0) {
    float4x4 EmitterWorld;
    float3 EmitterPosition;
    float Time;
    float DeltaTime;
    uint SpawnStart;
    uint SpawnCount;
    uint Capacity;
    uint SpawnSerial;
    float EmitterAge;
    uint DotShape;
    float EmitterPad_;
    uint TrailPoints;
    float TrailInterval;
    float TrailWidth;
    float Stretch;
    uint HasImage;   // 点は DotImage を見せる (でなければ DotShape)
    uint SheetCols;  // 絵のフレーム: 列と行
    uint SheetRows;
    uint SheetMode;  // 0: 生きている間にフレームを順に、1: 粒ごとに 1 フレーム
    uint EventMask;  // 書く知らせ: 1 生まれた、2 消えた、4 当たった
    uint EventMax;
    uint PerEvent;   // 子: 知らせ 1 つから出す数
    uint EventKind;  // 子: 読む知らせ
    float InheritVelocity;
    uint InheritColor;
    float2 EmitterPad2_;
};

cbuffer ViewCB : register(b2) {
    float4x4 ViewProj;
    float3 CamRight;
    float ViewPad0_;
    float3 CamUp;
    float ViewPad1_;
    float3 CamPos;
    float ViewPad2_;
};

// 粒が当たる相手 (CollideShapes / CollideDepth)。
struct CollisionShape {
    float3 center;
    uint type;  // 0 球 (sizeX: 半径)、1 箱 (軸、半分の大きさ)、2 カプセル (axisY、sizeY: 線の半分、sizeX: 半径)、3 平面 (axisY: 法線)
    float3 axisX;
    float sizeX;
    float3 axisY;
    float sizeY;
    float3 axisZ;
    float sizeZ;
};
StructuredBuffer<CollisionShape> Colliders : register(t1);
Texture2D<float> SceneDepth : register(t2);
Texture2DMS<float> SceneDepthMS : register(t3);

cbuffer CollideCB : register(b3) {
    float4x4 DepthViewProj;  // 絵のカメラ (前のフレーム)
    float4x4 DepthInverse;   // そのクリップ空間 -> ワールド
    float3 DepthEye;
    uint ColliderCount;
    float2 DepthSize;  // ピクセル
    uint DepthMode;    // 0 無し、1 SceneDepth、2 SceneDepthMS
    uint GravityFieldCount;
};

// 粒の知らせ (サブエミッター): 種類ごとのバッファーと、その数 (4 バイトずつ)。EventMask のビットが
// 立っていない種類は書かない (結びつけてもいない)。
struct ParticleEvent {
    float3 position;
    float size;
    float3 velocity;
    float eventPad_;
    float4 color;
};
RWStructuredBuffer<ParticleEvent> EventsBorn : register(u3);
RWStructuredBuffer<ParticleEvent> EventsDied : register(u4);
RWStructuredBuffer<ParticleEvent> EventsHit : register(u5);
RWByteAddressBuffer EventCounts : register(u6);

void SendEvent(uint kind, Particle p) {
    if ((EventMask & (1u << kind)) == 0) return;
    uint at;
    EventCounts.InterlockedAdd(kind * 4, 1, at);
    if (at >= EventMax) return;
    ParticleEvent e;
    e.position = p.position;
    e.size = p.size;
    e.velocity = p.velocity;
    e.eventPad_ = 0;
    e.color = p.color;
    if (kind == 0) EventsBorn[at] = e;
    else if (kind == 1) EventsDied[at] = e;
    else EventsHit[at] = e;
}

// 粒が物に当たった (自分で当たりを決めるモジュールは、これで知らせる: サブエミッターの「当たったとき」)。
void ParticleHit(Particle p) { SendEvent(2, p); }
// これより遅く面に近づいた粒は「当たった」と知らせない (床の上で止まっている粒が毎フレーム知らせない)。
static const float HitSpeed = 0.5;

uint Hash(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

struct Random {
    uint state;
};

// 0 (含む) .. 1 (含まない)
float Rand(inout Random r) {
    r.state = Hash(r.state + 0x9e3779b9u);
    return (r.state & 0xFFFFFFu) / 16777216.0;
}
float RandRange(inout Random r, float a, float b) { return lerp(a, b, Rand(r)); }
float2 RandInDisc(inout Random r) {
    float a = Rand(r) * 6.2831853;
    return float2(cos(a), sin(a)) * sqrt(Rand(r));
}
float3 RandOnSphere(inout Random r) {
    float z = Rand(r) * 2 - 1;
    float a = Rand(r) * 6.2831853;
    float s = sqrt(max(0, 1 - z * z));
    return float3(s * cos(a), s * sin(a), z);
}
float3 RandInSphere(inout Random r) { return RandOnSphere(r) * pow(Rand(r), 1.0 / 3.0); }

// 点のなめらかなノイズ (0..1): 煙の見た目。
float Hash2(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float Noise2(float2 x) {
    float2 i = floor(x), f = frac(x);
    float2 u = f * f * (3 - 2 * f);
    return lerp(lerp(Hash2(i), Hash2(i + float2(1, 0)), u.x), lerp(Hash2(i + float2(0, 1)), Hash2(i + float2(1, 1)), u.x), u.y);
}

// エミッター自身の空間にある点 / 向きを、ワールドで表したもの。
float3 EmitterPoint(float3 local) { return mul(EmitterWorld, float4(local, 1)).xyz; }
float3 EmitterDirection(float3 local) {
    float3 d = mul(EmitterWorld, float4(local, 0)).xyz;
    float n = dot(d, d);
    return n > 1e-12 ? d * rsqrt(n) : float3(0, 1, 0);
}
// 生まれた時 0 .. 寿命の終わりで 1
float LifeRatio(Particle p) { return saturate(p.age / max(p.lifetime, 1e-6)); }

// 面 (法線 n) に向かう速度の成分を折り返し: その `bounce` の分を押し戻し、面に沿った成分を
// `friction` だけ遅くする。
void Bounce(inout Particle p, float3 n, float bounce, float friction) {
    float vn = dot(p.velocity, n);
    if (vn < 0) {
        float3 along = p.velocity - n * vn;
        p.velocity = along * (1 - friction) - n * vn * bounce;
    }
}

// q が形の外にどれだけ出ているか (中なら 0 より小さい) と、出る向き (n)。
float ShapeDistance(CollisionShape s, float3 q, out float3 n) {
    float3 d = q - s.center;
    if (s.type == 0) {
        float len = length(d);
        n = len > 1e-6 ? d / len : float3(0, 1, 0);
        return len - s.sizeX;
    }
    if (s.type == 1) {
        float3 l = float3(dot(d, s.axisX), dot(d, s.axisY), dot(d, s.axisZ));
        float3 o = abs(l) - float3(s.sizeX, s.sizeY, s.sizeZ);
        float3 out3 = max(o, 0);
        float outside = length(out3);
        float3 ln;
        if (outside > 0) {
            ln = out3 * sign(l) / outside;
        } else if (o.x > o.y && o.x > o.z) {
            ln = float3(l.x < 0 ? -1 : 1, 0, 0);
        } else if (o.y > o.z) {
            ln = float3(0, l.y < 0 ? -1 : 1, 0);
        } else {
            ln = float3(0, 0, l.z < 0 ? -1 : 1);
        }
        n = normalize(ln.x * s.axisX + ln.y * s.axisY + ln.z * s.axisZ);
        return outside + min(max(o.x, max(o.y, o.z)), 0);
    }
    if (s.type == 2) {
        float t = clamp(dot(d, s.axisY), -s.sizeY, s.sizeY);
        float3 e = d - s.axisY * t;
        float len = length(e);
        n = len > 1e-6 ? e / len : s.axisX;
        return len - s.sizeX;
    }
    n = s.axisY;
    return dot(d, s.axisY);
}

// 粒がコライダーの形で跳ね返る (`vanish` なら、触れたまま進む); `radius`: 粒自身の大きさを形に
// 足す。どれかに触れたら true。
bool CollideShapes(inout Particle p, float dt, float bounce, float friction, bool vanish, float radius) {
    bool hit = false;
    for (uint i = 0; i < ColliderCount; ++i) {
        float3 n;
        float dist = ShapeDistance(Colliders[i], p.position + p.velocity * dt, n) - radius;
        if (dist >= 0) continue;
        if (!hit && (vanish || dot(p.velocity, n) < -HitSpeed)) ParticleHit(p);
        hit = true;
        if (vanish) {
            p.alive = 0;
            return true;
        }
        p.position += n * -dist;
        Bounce(p, n, bounce, friction);
    }
    return hit;
}

// ピクセルでの絵の深度 (0 近い .. 1 遠い) と、それが映すワールドの点。
float DepthAt(int2 px) {
    px = clamp(px, int2(0, 0), int2(DepthSize) - 1);
    return DepthMode == 2 ? SceneDepthMS.Load(px, 0) : SceneDepth.Load(int3(px, 0));
}
float3 DepthPoint(int2 px, float d) {
    float2 ndc = (float2(px) + 0.5) / DepthSize * float2(2, -2) + float2(-1, 1);
    float4 w = mul(DepthInverse, float4(ndc, d, 1));
    return w.xyz / w.w;
}

// 粒が、カメラに見えているもの - 絵の深度 - で跳ね返る (または触れたまま進む): 形はいらないが、
// 絵の外にあるものや隠れているものは無い。`thickness`: 面の裏へどれだけ深くまで入っても、まだ
// その面に触れているとみなすか (薄い壁: 小さく)。
bool CollideDepth(inout Particle p, float dt, float bounce, float friction, bool vanish, float thickness) {
    if (DepthMode == 0) return false;
    float3 q = p.position + p.velocity * dt;
    float4 c = mul(DepthViewProj, float4(q, 1));
    if (c.w <= 1e-4) return false;
    float3 ndc = c.xyz / c.w;
    if (abs(ndc.x) > 1 || abs(ndc.y) > 1 || ndc.z < 0 || ndc.z > 1) return false;
    int2 px = int2((ndc.xy * float2(0.5, -0.5) + 0.5) * DepthSize);
    float d = DepthAt(px);
    if (d >= 1) return false;  // 何も描かれていない
    float3 surface = DepthPoint(px, d);
    float behind = distance(q, DepthEye) - distance(surface, DepthEye);
    if (behind < 0 || behind > thickness) return false;
    if (vanish) {
        ParticleHit(p);
        p.alive = 0;
        return true;
    }
    float3 a = DepthPoint(px + int2(1, 0), DepthAt(px + int2(1, 0)));
    float3 b = DepthPoint(px + int2(0, 1), DepthAt(px + int2(0, 1)));
    float3 n = cross(b - surface, a - surface);
    float len = length(n);
    n = len > 1e-9 ? n / len : normalize(DepthEye - surface);
    if (dot(n, DepthEye - surface) < 0) n = -n;
    if (dot(p.velocity, n) < -HitSpeed) ParticleHit(p);
    p.position = surface + n * 0.01;
    Bounce(p, n, bounce, friction);
    return true;
}
)";

// モジュールが呼ぶ重力の場 (力 モジュールの「重力の場に従う」): その粒の場所の場の重力 × `scale` (範囲の外: `fallback`)。
constexpr char kFieldsGravity[] = R"(
float3 FieldsGravity(float3 position, float3 fallback, float scale) { return GravityFieldsAt(position, fallback, scale, GravityFieldCount); }
)";

constexpr char kKernelsHead[] = R"(
RWStructuredBuffer<Particle> Particles : register(u0);
RWStructuredBuffer<float4> Trails : register(u1);  // 粒ごとに TrailPoints 個 (リング: trailHead が一番新しい)
RWByteAddressBuffer AliveCount : register(u2);      // 更新のあとに生きている粒 (数える間だけ結びつける)
StructuredBuffer<ParticleEvent> InEvents : register(t6);  // 子: 親の知らせ (EventKind の種類)
ByteAddressBuffer InEventCounts : register(t7);           // 子: 親の知らせの数 (種類ごとに 4 バイト)
RWByteAddressBuffer EventHead : register(u7);             // 子: 次の粒を置く場所 (GPU の上で進める)

Particle NewParticle(uint seed) {
    Particle p = (Particle)0;
    p.position = EmitterPosition;
    p.lifetime = 1;
    p.color = float4(1, 1, 1, 1);
    p.startColor = p.color;
    p.size = 0.1;
    p.startSize = p.size;
    p.alive = 1;
    p.seed = seed;
    return p;
}

void SpawnModules(inout Particle p, inout Random rnd) {
)";

constexpr char kUpdateHead[] = R"(}

void Place(uint slot, Particle p) {
    for (uint k = 0; k < TrailPoints; ++k) Trails[slot * TrailPoints + k] = float4(p.position, 0);
    Particles[slot] = p;
    SendEvent(0, p);
}

[numthreads(64, 1, 1)]
void SpawnMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= SpawnCount) return;
    LoadParams();
    Particle p = NewParticle(Hash(SpawnSerial + id.x));
    Random rnd;
    rnd.state = p.seed;
    SpawnModules(p, rnd);
    Place((SpawnStart + id.x) % Capacity, p);
}

// 子がこのフレームに出す数: 親の知らせ x PerEvent (多くても置き場所の数まで)。
uint EventTotal() {
    uint count = min(InEventCounts.Load(EventKind * 4), EventMax);
    return min(count * max(PerEvent, 1u), Capacity);
}

[numthreads(64, 1, 1)]
void EventSpawnMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= EventTotal()) return;
    LoadParams();
    uint head = EventHead.Load(0);
    ParticleEvent ev = InEvents[id.x / max(PerEvent, 1u)];
    Particle p = NewParticle(Hash(asuint(Time) ^ Hash(head + id.x + 0x632be5abu)));
    Random rnd;
    rnd.state = p.seed;
    SpawnModules(p, rnd);
    p.position += ev.position - EmitterPosition;
    p.velocity += ev.velocity * InheritVelocity;
    if (InheritColor != 0) {
        p.color *= ev.color;
        p.startColor *= ev.color;
    }
    Place((head + id.x) % Capacity, p);
}

[numthreads(1, 1, 1)]
void EventHeadMain(uint3 id : SV_DispatchThreadID) {
    EventHead.Store(0, (EventHead.Load(0) + EventTotal()) % max(Capacity, 1u));
}

[numthreads(64, 1, 1)]
void UpdateMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= Capacity) return;
    Particle p = Particles[id.x];
    if (p.alive == 0) return;
    LoadParams();
    float dt = DeltaTime;
    Random rnd;
    rnd.state = Hash(p.seed ^ asuint(p.age) ^ asuint(Time));
)";

constexpr char kDrawing[] = R"(    if (p.alive != 0) {
        p.position += p.velocity * dt;
        p.rotation += p.spin * dt;
        p.age += dt;
        if (p.age >= p.lifetime) p.alive = 0;
        if (TrailPoints > 0) {
            p.trailTimer += dt;
            if (p.trailTimer >= TrailInterval) {
                p.trailTimer = 0;
                p.trailHead = (p.trailHead + 1) % TrailPoints;
                Trails[id.x * TrailPoints + p.trailHead] = float4(p.position, 1);
            }
        }
    }
    if (p.alive == 0) SendEvent(1, p);
    Particles[id.x] = p;
    if (p.alive != 0) AliveCount.InterlockedAdd(0, 1);
}

StructuredBuffer<Particle> Drawn : register(t0);
StructuredBuffer<float4> DrawnTrails : register(t4);
Texture2D DotImage : register(t5);
SamplerState DotSampler : register(s0);

// 粒の色と絵は画面の色 (sRGB)。描き先は 3D の HDR の絵 (線形の光) なので、書く前に直す。
float3 ParticleLight(float3 c) {
    c = saturate(c);
    return c <= 0.04045 ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4);
}

struct ParticleOut {
    float4 position : SV_Position;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float life : TEXCOORD1;                // 寿命の 0..1 (絵のフレーム)
    nointerpolation uint seed : TEXCOORD2;  // 粒自身の値 (自分のフレーム、自分の煙)
};

ParticleOut Hidden() {
    ParticleOut o;
    o.position = float4(0, 0, 2, 1);  // 絵の外: 何も描かない
    o.color = 0;
    o.uv = 0;
    o.life = 0;
    o.seed = 0;
    return o;
}

// カメラに向いた四角 (Stretch なら、速度の向きに長く: 火花)。
ParticleOut ParticleVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    Particle p = Drawn[instance];
    if (p.alive == 0 || !(p.size > 0)) return Hidden();
    const float2 corners[6] = {float2(-1, -1), float2(-1, 1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(1, -1)};
    float2 c = corners[vertex];
    float3 world;
    float speed = length(p.velocity);
    if (Stretch > 0 && speed > 1e-4) {
        float3 along = p.velocity / speed;
        float3 side = cross(along, CamPos - p.position);
        float sl = length(side);
        side = sl > 1e-8 ? side / sl : CamRight;
        float len = p.size + speed * Stretch;
        world = p.position + along * (c.y * len * 0.5) + side * (c.x * p.size * 0.5);
    } else {
        float s, k;
        sincos(p.rotation, s, k);
        float2 r = float2(c.x * k - c.y * s, c.x * s + c.y * k) * (p.size * 0.5);
        world = p.position + CamRight * r.x + CamUp * r.y;
    }
    ParticleOut o;
    o.position = mul(ViewProj, float4(world, 1));
    o.color = p.color;
    o.uv = c;
    o.life = LifeRatio(p);
    o.seed = p.seed;
    return o;
}

float4 ParticlePS(ParticleOut i) : SV_Target {
    // 絵 (フレームつき: 列 x 行のシート、左から右、上から下)。
    if (HasImage != 0) {
        uint cols = max(SheetCols, 1), rows = max(SheetRows, 1), frames = cols * rows;
        uint f = SheetMode == 0 ? min((uint)(i.life * frames), frames - 1) : i.seed % frames;
        float2 cell = float2(f % cols, f / cols);
        float2 uv = (cell + float2(i.uv.x * 0.5 + 0.5, 0.5 - i.uv.y * 0.5)) / float2(cols, rows);
        float4 t = DotImage.Sample(DotSampler, uv);
        return float4(ParticleLight(i.color.rgb * t.rgb), saturate(i.color.a * t.a));
    }
    float d2 = dot(i.uv, i.uv);
    float a = 1;
    if (DotShape == 0) {  // やわらかい
        a = saturate(1 - d2);
        a *= a;
    } else if (DotShape == 1) {  // くっきり
        float w = max(fwidth(d2), 1e-4);
        a = saturate((1 - d2) / w);
    } else if (DotShape == 3) {  // 星: 光の十字とその真ん中
        float glow = 0.015 / (abs(i.uv.x * i.uv.y) + 0.015);
        a = saturate(max(glow * saturate(1 - d2), saturate(1 - d2 * 6)));
    } else if (DotShape == 4) {  // 煙: やわらかく、むらがある
        float n = Noise2(i.uv * 2.5 + float(i.seed % 997) * 0.37) * 0.6 + Noise2(i.uv * 5 + float(i.seed % 331)) * 0.4;
        a = saturate(1 - d2) * saturate(n * 1.4 - 0.15);
    }
    return float4(ParticleLight(i.color.rgb), saturate(i.color.a * a));
}

// トレイル: 粒がいた所 (新しい順; 0 が今いる所)。
float3 TrailPoint(Particle p, uint instance, uint i) {
    if (i == 0) return p.position;
    uint k = (p.trailHead + TrailPoints - (i - 1)) % TrailPoints;
    return DrawnTrails[instance * TrailPoints + k].xyz;
}

// トレイルの点を通る帯。カメラに向き、端へ向かって細く薄くなる。
ParticleOut TrailVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID) {
    Particle p = Drawn[instance];
    uint seg = vertex / 6;
    if (p.alive == 0 || TrailPoints == 0 || seg >= TrailPoints) return Hidden();
    const float2 corners[6] = {float2(0, -1), float2(0, 1), float2(1, 1), float2(0, -1), float2(1, 1), float2(1, -1)};
    float2 c = corners[vertex % 6];
    float3 a = TrailPoint(p, instance, seg);
    float3 b = TrailPoint(p, instance, seg + 1);
    float3 pos = lerp(a, b, c.x);
    float3 dir = b - a;
    if (dot(dir, dir) < 1e-12) dir = CamUp;
    float3 side = cross(dir, CamPos - pos);
    float sl = length(side);
    side = sl > 1e-8 ? side / sl : CamRight;
    float f = (seg + c.x) / TrailPoints;  // 粒の所で 0 .. トレイルの端で 1
    ParticleOut o;
    o.position = mul(ViewProj, float4(pos + side * (c.y * p.size * TrailWidth * (1 - f) * 0.5), 1));
    o.color = float4(p.color.rgb, p.color.a * (1 - f));
    o.uv = float2(c.y, f);
    o.life = 0;
    o.seed = 0;
    return o;
}

float4 TrailPS(ParticleOut i) : SV_Target {
    float a = saturate(1 - i.uv.x * i.uv.x);
    return float4(ParticleLight(i.color.rgb), saturate(i.color.a * a));
}
)";

// モジュールの値 (またはその初期値) の中の `param` の値。
std::array<float, 4> ValueOf(const ModuleParam& param, std::span<const ParticleValue> values) {
    for (const ParticleValue& v : values) {
        if (v.name == param.name) return {v.x, v.y, v.z, v.w};
    }
    return param.value;
}

uint32_t AttrBytes(const std::string& type) {
    if (type == "float2") return 8;
    if (type == "float3") return 12;
    if (type == "float4") return 16;
    return 4;
}

}  // namespace

EmitterShader AssembleShader(std::span<const ModuleInput> modules) {
    EmitterShader out;
    // 粒: 標準の値、そのあと各 attr を 1 度ずつ (2 つのモジュールが同じ型の 1 つを共有してもよい)。
    std::string attrs;
    std::vector<std::pair<std::string, std::string>> seen;
    out.stride = kStandardBytes;
    for (const ModuleInput& m : modules) {
        if (!m.source) continue;
        for (const ModuleAttr& a : m.source->attrs) {
            bool same = false;
            for (const auto& [name, type] : seen) {
                if (name != a.name) continue;
                same = true;
                if (type != a.type) out.errors.push_back({a.line, ModuleErrorKind::SameName, a.name});
            }
            if (same) continue;
            seen.emplace_back(a.name, a.type);
            attrs += std::format("    {} {};\n", a.type, a.name);
            out.stride += AttrBytes(a.type);
        }
    }
    std::string& h = out.hlsl;
    h += "#line 1 \"particles\"\n";
    h += kParticle;
    h += attrs;
    h += "};\n";
    h += kCommon;
    h += GravityFieldsHlsl();
    h += kFieldsGravity;
    uint32_t slot = 0;
    for (const ModuleInput& m : modules) {
        if (m.source) slot += static_cast<uint32_t>(m.source->params.size());
    }
    out.paramSlots = std::max<uint32_t>(1, slot);
    h += std::format("\ncbuffer ParamsCB : register(b1) {{\n    float4 P[{}];\n}};\n", out.paramSlots);
    // 各モジュールを自分の名前空間に入れる: その param (P から LoadParams が設定する)、そのあと 1 行目から
    // そのコード。
    std::string load = "\nvoid LoadParams() {\n";
    slot = 0;
    for (size_t i = 0; i < modules.size(); ++i) {
        const ModuleInput& m = modules[i];
        if (!m.source) continue;
        h += std::format("\nnamespace M{} {{\n", i);
        for (const ModuleParam& p : m.source->params) {
            h += std::format("static {} {};\n", shader::HlslType(p.type), p.name);
            load += std::format("    M{}::{} = {};\n", i, p.name, shader::LoadFrom(p.type, std::format("P[{}]", slot++)));
        }
        std::string file = m.file;
        for (char& c : file) {
            if (c == '"' || c == '\\') c = '/';
        }
        h += std::format("#line 1 \"{}\"\n", file);
        h += m.source->code;
        h += std::format("\n}}\n#line 1 \"particles-{}\"\n", i);
    }
    load += "}\n";
    h += load;
    h += kKernelsHead;
    for (size_t i = 0; i < modules.size(); ++i) {
        if (modules[i].source && modules[i].source->hasSpawn) h += std::format("    M{}::Spawn(p, rnd);\n", i);
    }
    h += kUpdateHead;
    for (size_t i = 0; i < modules.size(); ++i) {
        if (modules[i].source && modules[i].source->hasUpdate) h += std::format("    if (p.alive != 0) M{}::Update(p, dt, rnd);\n", i);
    }
    h += kDrawing;
    return out;
}

std::string_view GravityFieldsHlsl() {
    // ★ 物理の Gravity.cpp (InsideReach・DepthInside・EdgeShare・ExitDistance・FieldGravity・GravityAt) と同じ式。変えたら両方を直す。
    static constexpr char kGravity[] = R"(
struct GravityField {
    float3 position;
    uint shape;      // 0 向き、1 点、2 線、3 外へ (軸から)、4 外へ (中心から)
    float3 axisX;
    uint reach;      // 0 球、1 箱、2 カプセル、3 どこまでも
    float3 axisY;
    uint falloff;    // 0 一定、1 距離の 2 乗
    float3 axisZ;
    uint work;       // 0 下にする、1 引き寄せる
    float3 direction;
    float strength;
    float3 half;
    float radius;
    int priority;
    uint blend;      // 0 近い方だけ、1 距離で混ぜる、2 足す
    float edgeBlend;
    float edgeRatio;
    uint flat;
    float3 gravityPad_;
};
StructuredBuffer<GravityField> GravityFields : register(t8);

static const float GfTiny = 1e-6;
static const float GfFar = 1e30;

float3 GfLocal(GravityField s, float3 v) { return float3(dot(v, s.axisX), dot(v, s.axisY), dot(v, s.axisZ)); }

bool GfInsideLocal(GravityField s, float3 l) {
    if (s.reach == 0) return dot(l, l) <= s.radius * s.radius;
    if (s.reach == 1) return abs(l.x) <= s.half.x && abs(l.y) <= s.half.y && abs(l.z) <= s.half.z;
    if (s.reach == 2) {
        float3 d = float3(l.x, l.y - clamp(l.y, -s.half.y, s.half.y), l.z);
        return dot(d, d) <= s.radius * s.radius;
    }
    return true;
}

float GfDepthInside(GravityField s, float3 p) {
    float3 l = GfLocal(s, p - s.position);
    if (s.reach == 0) return s.radius - length(l);
    if (s.reach == 1) {
        float3 m = s.half - abs(l);
        return min(m.x, min(m.y, m.z));
    }
    if (s.reach == 2) return s.radius - length(float3(l.x, l.y - clamp(l.y, -s.half.y, s.half.y), l.z));
    return GfFar;
}

float GfEdgeShare(GravityField s, float3 p) {
    if (!(s.edgeBlend > 0) || s.reach == 3) return 1;
    return saturate(GfDepthInside(s, p) / s.edgeBlend);
}

float GfExitDistance(GravityField s, float3 p, float3 dir) {
    float3 l = GfLocal(s, p - s.position);
    float3 u = GfLocal(s, dir);
    if (s.reach == 0) {
        float b = dot(l, u), c = dot(l, l) - s.radius * s.radius;
        return max(0, -b + sqrt(max(b * b - c, 0)));
    }
    if (s.reach == 1) {
        float t = GfFar;
        [unroll] for (int k = 0; k < 3; ++k) {
            if (u[k] > GfTiny) t = min(t, (s.half[k] - l[k]) / u[k]);
            if (u[k] < -GfTiny) t = min(t, (-s.half[k] - l[k]) / u[k]);
        }
        return max(t, 0);
    }
    if (s.reach == 2) {
        if (!GfInsideLocal(s, l)) return 0;
        float lo = 0, hi = 2 * (s.radius + s.half.y) + length(l) + 1;
        for (int i = 0; i < 40; ++i) {
            float mid = (lo + hi) * 0.5;
            if (GfInsideLocal(s, l + u * mid)) lo = mid;
            else hi = mid;
        }
        return lo;
    }
    return GfFar;
}

struct GfPull {
    float3 dir;
    float3 away;
    float distance;
};

GfPull GfToPoint(GravityField s, float3 p) {
    GfPull l;
    float3 v = s.position - p;
    l.distance = length(v);
    l.dir = 0;
    l.away = 0;
    if (l.distance > GfTiny) {
        l.dir = v / l.distance;
        l.away = -l.dir;
    }
    return l;
}

GfPull GfToLine(GravityField s, float3 p) {
    GfPull l;
    float3 w = p - s.position;
    float3 radial = w - s.axisY * dot(w, s.axisY);
    l.distance = length(radial);
    l.dir = 0;
    l.away = 0;
    if (l.distance > GfTiny) {
        l.away = radial / l.distance;
        l.dir = -l.away;
    }
    return l;
}

GfPull GfLineOf(GravityField s, float3 p) {
    GfPull l;
    if (s.shape == 0) {
        l.dir = s.direction;
        l.away = 0;
        l.distance = length(p - s.position);
    } else if (s.shape == 1) {
        l = GfToPoint(s, p);
    } else if (s.shape == 2) {
        l = GfToLine(s, p);
    } else {
        if (s.shape == 4) l = GfToPoint(s, p);  // (HLSL の ?: は構造体を選べない)
        else l = GfToLine(s, p);
        l.dir = -l.dir;
        l.away = l.dir;
    }
    return l;
}

float3 GfGravity(GravityField s, float3 p, out float distance) {
    GfPull pull = GfLineOf(s, p);
    distance = pull.distance;
    float strength = max(s.strength, 0);
    if (s.falloff == 1 && s.reach != 3 && s.shape != 0 && length(pull.away) > GfTiny) {
        float edge = pull.distance + GfExitDistance(s, p, pull.away);
        float d0 = edge * sqrt(clamp(s.edgeRatio, 0.0001, 1));
        if (pull.distance > d0 && pull.distance > GfTiny) strength *= (d0 / pull.distance) * (d0 / pull.distance);
    }
    return pull.dir * strength;
}

// 場 `s` から見た点 (2D の場: 平面 z = 0 に落とす) と、その場の重力 (2D: z は 0)。
float3 GfPoint(GravityField s, float3 p) { return s.flat != 0 ? float3(p.xy, 0) : p; }
float3 GfFlat(GravityField s, float3 g) { return s.flat != 0 ? float3(g.xy, 0) : g; }

bool GfDone(uint2 done, uint k) { return ((k < 32 ? done.x : done.y) & (1u << (k & 31))) != 0; }
void GfMark(inout uint2 done, uint k) {
    if (k < 32) done.x |= 1u << k;
    else done.y |= 1u << (k - 32);
}
bool GfRanged(GravityField s) { return s.reach != 3; }

float3 GravityFieldsAt(float3 position, float3 fallback, float scale, uint count) {
    count = min(count, 64u);
    // 引き寄せる: 範囲の中の全部を割合だけ足す。fallback (シーンの重力の代わり) は範囲の中の場の割合で消える。
    float3 pulls = 0;
    float keep = 1;
    for (uint i = 0; i < count; ++i) {
        GravityField s = GravityFields[i];
        float3 p = GfPoint(s, position);
        if (!GfInsideLocal(s, GfLocal(s, p - s.position))) continue;
        float share = GfEdgeShare(s, p);
        keep *= 1 - share;
        if (s.work == 1) {
            float d;
            pulls += GfFlat(s, GfGravity(s, p, d)) * share;
        }
    }
    // 下にする: 組 (同じ優先度・範囲のある / なし。並べてある) ごとに、近い順に。一番近い場の混ぜ方で。
    float3 down = 0;
    float left = 1;
    uint2 done = 0;
    uint a = 0;
    [loop] while (a < count && left > 0) {
        uint b = a + 1;
        while (b < count && GravityFields[b].priority == GravityFields[a].priority && GfRanged(GravityFields[b]) == GfRanged(GravityFields[a])) ++b;
        [loop] while (left > 0) {
            int best = -1;
            float bestD = 0;
            for (uint k = a; k < b; ++k) {
                GravityField s = GravityFields[k];
                if (s.work != 0 || GfDone(done, k)) continue;
                float3 p = GfPoint(s, position);
                if (!GfInsideLocal(s, GfLocal(s, p - s.position))) {
                    GfMark(done, k);
                    continue;
                }
                float d = GfLineOf(s, p).distance;
                if (best < 0 || d < bestD) {
                    best = int(k);
                    bestD = d;
                }
            }
            if (best < 0) break;
            uint mode = GravityFields[best].blend;
            if (mode == 0) {
                GravityField s = GravityFields[best];
                float3 p = GfPoint(s, position);
                float d;
                float share = GfEdgeShare(s, p);
                down += GfFlat(s, GfGravity(s, p, d)) * (share * left);
                left *= 1 - share;
                GfMark(done, uint(best));
                continue;
            }
            float3 sum = 0;
            float weights = 0, none = 1;
            for (uint k = a; k < b; ++k) {
                GravityField s = GravityFields[k];
                if (s.work != 0 || GfDone(done, k)) continue;
                float3 p = GfPoint(s, position);
                float d;
                float3 g = GfFlat(s, GfGravity(s, p, d));
                float share = GfEdgeShare(s, p);
                none *= 1 - share;
                float w = mode == 2 ? share : share / max(d * d, 1e-4);
                sum += g * w;
                weights += w;
                GfMark(done, k);
            }
            float3 tier = mode == 2 ? sum : (weights > 0 ? sum * ((1 - none) / weights) : float3(0, 0, 0));
            down += tier * left;
            left *= none;
            break;
        }
        a = b;
    }
    return (down + pulls) * scale + fallback * keep;
}
)";
    return kGravity;
}

std::string_view LineShaderHlsl() {
    static constexpr char kLine[] = R"(
cbuffer LineCB : register(b0) {
    float4x4 LineViewProj;
    float4 GlowColor;
    float4 CoreColor;
    float CoreWidth;
    float Brightness;
    float2 LinePad_;
};

struct LineVertex {
    float3 position;
    float across;  // -1 .. 1
    float along;   // 0 .. 1
    float alpha;
};
StructuredBuffer<LineVertex> LineVertices : register(t0);

struct LineOut {
    float4 position : SV_Position;
    float across : TEXCOORD0;
    float alpha : TEXCOORD1;
};

LineOut LineVS(uint vertex : SV_VertexID) {
    LineVertex v = LineVertices[vertex];
    LineOut o;
    o.position = mul(LineViewProj, float4(v.position, 1));
    o.across = v.across;
    o.alpha = v.alpha;
    return o;
}

// 色は画面の色 (sRGB)。描き先は 3D の HDR の絵 (線形の光) なので直す (粒と同じ)。
float3 LineLight(float3 c) {
    c = saturate(c);
    return c <= 0.04045 ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4);
}

// 真ん中の明るい芯と、外へ薄くなる光のにじみ。
float4 LinePS(LineOut i) : SV_Target {
    float x = abs(i.across);
    float glow = 1 - x;
    glow *= glow;
    float core = CoreWidth > 0 ? 1 - smoothstep(CoreWidth * 0.6, CoreWidth, x) : 0;
    float3 c = lerp(GlowColor.rgb, CoreColor.rgb, core);
    float a = max(glow * GlowColor.a, core * CoreColor.a) * i.alpha * Brightness;
    return float4(LineLight(c), saturate(a));
}
)";
    return kLine;
}

std::vector<float> PackParams(std::span<const ModuleInput> modules) {
    std::vector<float> out;
    for (const ModuleInput& m : modules) {
        if (!m.source) continue;
        for (const ModuleParam& p : m.source->params) {
            const std::array<float, 4> v = ValueOf(p, m.values);
            out.insert(out.end(), v.begin(), v.end());
        }
    }
    if (out.empty()) out.assign(4, 0.f);
    return out;
}

}  // namespace rm::particles
