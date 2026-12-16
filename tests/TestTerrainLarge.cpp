// 大きな地形 (docs/TERRAIN.md 段階 10): 区画を別のファイルに分ける (形式 2・印・前の形式の読み・書くのは変わった区画だけ)・
// 置き場の Undo の写し (Replace)・粗い高さと代わりの区画・区画を別に焼いた地形をゲームで順に読む (Stream)・CDLOD の節の
// 選び方 (近いほど細かい・となりの段の違いは 1 まで・隙間なく覆う・画面の外・平行投影) と高さの絵・スクリプトの筆の式。

#include "Test.h"

#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Cdlod.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"
#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include "base/Json.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
#include <string>
#include <utility>

using namespace rm;
using namespace rm::terrain;
using namespace rm::game_x_terrain;

namespace {

// 起伏のある地形 (点ごとに違う高さ)。
TerrainData Hilly(int chunksX, int chunksZ) {
    TerrainSize size;
    size.cell = 1.f;
    size.chunksX = chunksX;
    size.chunksZ = chunksZ;
    size.low = -10.f;
    size.high = 60.f;
    TerrainData t = NewTerrain(size, "土");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        for (int j = 0; j < c->depth; ++j) {
            for (int i = 0; i < c->width; ++i) {
                const float px = static_cast<float>(c->x * kChunkCells + i), pz = static_cast<float>(c->z * kChunkCells + j);
                c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(10.f * std::sin(px * 0.05f) + 6.f * std::cos(pz * 0.08f), -10.f, 60.f), -10.f, 60.f);
            }
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return t;
}

using Parts = std::map<std::pair<int, int>, std::string>;

TerrainStore::PartWriter Collect(Parts& parts, int* writes = nullptr) {
    return [&parts, writes](int x, int z, std::string_view bytes) {
        parts[{x, z}] = std::string(bytes);
        if (writes) ++*writes;
        return true;
    };
}

TerrainStore::Reader ReadFrom(const std::string& head, const Parts& parts, int* reads = nullptr) {
    return TerrainStore::Reader{[&head](const AssetRef&) -> std::optional<std::string> { return head; },
                                [&parts, reads](const AssetRef&, int x, int z) -> std::optional<std::string> {
                                    if (reads) ++*reads;
                                    const auto it = parts.find({x, z});
                                    if (it == parts.end()) return std::nullopt;
                                    return it->second;
                                }};
}

bool SameHeights(const TerrainData& a, const TerrainData& b) {
    if (a.chunks.size() != b.chunks.size()) return false;
    for (size_t i = 0; i < a.chunks.size(); ++i) {
        if (a.chunks[i]->heights != b.chunks[i]->heights) return false;
    }
    return true;
}

}  // namespace

RM_TEST(TerrainLarge_LimitIs8192Cells) {
    static_assert(kMaxCellsPerSide == 8192 && kMaxChunksPerSide == 128);
    CHECK(!SizeProblem({1.f, 128, 128, -100.f, 400.f}).has_value());
    CHECK(SizeProblem({1.f, 128, 129, -100.f, 400.f}).has_value());
    const TerrainData t = Hilly(1, 1);
    CHECK(GrowTerrain(t, 0, 127, 0, 0).has_value());  // 128 区画までは広げられる
    CHECK(!GrowTerrain(t, 0, 128, 0, 0).has_value());
    // 区画の数の欄も 128 まで (インスペクターが丸めない)。
    TerrainFile f;
    f.chunksX = 128;
    f.chunksZ = 100;
    std::string err;
    const auto back = ReadTerrainFile(WriteTerrainFile(f), &err);
    CHECK(back && back->chunksX == 128 && back->chunksZ == 100);
}

RM_TEST(TerrainLarge_SplitFileRoundTrip) {
    StoredTerrain s;
    s.data = Hilly(3, 2);
    s.data.foliage.push_back({4, AssetRef{"0123456789abcdef0123456789abcd77"}});
    s.editable = true;
    Parts parts;
    int writes = 0;
    const std::string head = TerrainStore::Write(s, Collect(parts, &writes));
    CHECK(writes == 6 && parts.size() == 6);
    std::string err;
    const auto file = ReadTerrainFile(head, &err);
    CHECK(file && file->format == kTerrainFormat && file->chunks.empty() && !file->stamps.empty());
    CHECK(file && file->foliage.size() == 1 && file->foliage[0].id == 4);  // (草木の種類も見出しに書く)
    const auto corner = parts.find({2, 1});
    CHECK(corner != parts.end() && corner->second.find(kChunkPartKind) != std::string::npos);
    // 区画のファイルと一緒なら読める。どれかが無い・別の区画の中身: 読めない。
    auto part = [&](int x, int z) -> std::optional<std::string> {
        const auto it = parts.find({x, z});
        return it == parts.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    const auto back = file ? DecodeSplitTerrain(*file, part, &err) : std::nullopt;
    CHECK(back && SameHeights(*back, s.data));
    CHECK(file && !DecodeTerrain(*file, &err));  // (区画が中に無い)
    Parts broken = parts;
    broken.erase({1, 0});
    CHECK(file && !DecodeSplitTerrain(*file, [&](int x, int z) -> std::optional<std::string> {
        const auto it = broken.find({x, z});
        return it == broken.end() ? std::nullopt : std::optional<std::string>(it->second);
    }, &err) && err.find("1_0") != std::string::npos);
    broken = parts;
    broken[{1, 0}] = parts[{0, 0}];
    CHECK(file && !DecodeSplitTerrain(*file, [&](int x, int z) -> std::optional<std::string> { return broken.at({x, z}); }, &err) && err.find("別の区画") != std::string::npos);
    // 印の並び: 数が合わない・壊れている: 全部 0。
    const std::vector<uint64_t> stamps{1, 0xFFFFFFFFFFFFFFFFull, 42};
    CHECK(DecodeStamps(EncodeStamps(stamps), 3) == stamps);
    CHECK(DecodeStamps(EncodeStamps(stamps), 4) == std::vector<uint64_t>(4, 0));
    CHECK(DecodeStamps("@@", 1) == std::vector<uint64_t>(1, 0));
    // 区画のファイルの知らないキー・新しい形式。
    CHECK(!ReadChunkPart(R"({"kind": "rm_engine.terrain_chunk", "format": 2})", &err) && err.find("新しい版") != std::string::npos);
    CHECK(!ReadChunkPart(R"({"kind": "rm_engine.terrain"})", &err));
}

RM_TEST(TerrainLarge_StoreReadsOnlyChangedChunkFiles) {
    StoredTerrain made;
    made.data = Hilly(2, 2);
    made.editable = true;
    Parts parts;
    std::string head = TerrainStore::Write(made, Collect(parts));
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd11"};
    int reads = 0;
    const TerrainStore::Reader read = ReadFrom(head, parts, &reads);
    StoredTerrain* s = store.Get(ref, read, nullptr, 0.0, true);
    CHECK(s && s->editable && reads == 4 && SameHeights(s->data, made.data));
    if (!s) return;
    // 見出しだけ変わった (インスペクターで層の名前): 区画のファイルは読まない。区画は前の写しのまま。
    const auto before = s->data.chunks;
    const uint64_t generation = s->generation;
    std::string err;
    auto file = ReadTerrainFile(head, &err);
    CHECK(file.has_value());
    if (!file) return;
    file->layers[0].name = "草地";
    head = WriteTerrainFile(*file);
    reads = 0;
    store.Get(ref, read, nullptr, 1.0, true, true);
    CHECK(reads == 0 && s->data.layers[0].name == "草地" && s->data.chunks == before && s->generation == generation);
    // 筆で 1 つの区画だけ変える: 書くのはその区画のファイルだけ。自分の書いた見出しは読み直さない。
    BrushSettings b;
    b.radius = 3.f;
    b.strength = 1.f;
    CHECK(ApplyStamp(s->data, BrushTool::Raise, b, false, {10, 10}).size() == 1);
    int writes = 0;
    head = TerrainStore::Write(*s, Collect(parts, &writes));
    CHECK(writes == 1);
    reads = 0;
    store.Get(ref, read, nullptr, 2.0, true, true);
    CHECK(reads == 0);
    // ほかのプログラムが見出しを書き直した (印は同じ): やはり読まない。印の変わった区画だけ読む。
    TerrainStore other;
    reads = 0;
    StoredTerrain* o = other.Get(ref, read, nullptr, 0.0, true);
    CHECK(o && reads == 4 && SameHeights(o->data, s->data));
    // 区画のファイルが無い: 読めない (知らせる)。
    parts.erase({1, 1});
    TerrainStore third;
    CHECK(!third.Get(ref, read, nullptr, 0.0, true));
}

RM_TEST(TerrainLarge_ReaderWithoutPartsWaits) {
    StoredTerrain made;
    made.data = Hilly(1, 2);
    made.editable = true;
    Parts parts;
    const std::string head = TerrainStore::Write(made, Collect(parts));
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd12"};
    // 地形のアセットしか読めない読み方 (スクリプトなど): 無いことにして、知らせない。読める読み方が来たら読む。
    const TerrainStore::Reader only = [&](const AssetRef&) -> std::optional<std::string> { return head; };
    CHECK(store.Get(ref, only, nullptr, 0.0, false) == nullptr);
    StoredTerrain* s = store.Get(ref, ReadFrom(head, parts), nullptr, 0.1, false);
    CHECK(s && s->data.chunks.size() == 2);
    CHECK(store.Get(ref, only, nullptr, 0.2, false) == s);  // (読んだ後は読み方を問わない)
}

RM_TEST(TerrainLarge_FormatOneIsReadAndWrittenSplit) {
    // 区画が中にある前の形式 (format 1) も読める。次に書くときに全部の区画をファイルに分ける。
    auto doc = json::Parse(WriteTerrainFile(EncodeTerrain(Hilly(2, 1))));
    CHECK(doc.has_value());
    if (!doc) return;
    doc->Set("format", 1);
    const std::string old = json::Write(*doc);
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd13"};
    StoredTerrain* s = store.Get(ref, [&](const AssetRef&) -> std::optional<std::string> { return old; }, nullptr, 0.0, true);
    CHECK(s && s->editable && s->data.chunks.size() == 2);
    if (!s) return;
    CHECK(TerrainStore::Write(*s).find("\"heights\"") != std::string::npos);  // (書く道が無ければ中に)
    Parts parts;
    int writes = 0;
    const std::string head = TerrainStore::Write(*s, Collect(parts, &writes));
    std::string err;
    const auto file = ReadTerrainFile(head, &err);
    CHECK(writes == 2 && file && file->format == 2 && file->chunks.empty());
    // 書けなかった区画は、次に書くときにもう 1 度書く (印は 0)。
    StoredTerrain again;
    again.data = Hilly(2, 1);
    again.editable = true;
    int tries = 0;
    TerrainStore::Write(again, [&](int x, int, std::string_view) {
        ++tries;
        return x != 1;
    });
    writes = 0;
    TerrainStore::Write(again, Collect(parts, &writes));
    CHECK(tries == 2 && writes == 1);
}

RM_TEST(TerrainLarge_ReplaceKeepsSharedChunks) {
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd14"};
    std::string err;
    CHECK(store.Adopt(ref, WriteTerrainFile(EncodeTerrain(Hilly(2, 2))), &err));
    StoredTerrain* s = store.Loaded(ref);
    CHECK(s != nullptr);
    if (!s) return;
    const TerrainData before = s->data;
    const uint64_t generation = s->generation;
    // 層だけ変えた写し: 大きさが同じ = generation はそのまま。区画は同じ写しを指す。
    TerrainData renamed = before;
    renamed.layers[0].name = "岩";
    TerrainStore::Replace(*s, renamed);
    CHECK(s->generation == generation && s->data.chunks == before.chunks && s->data.layers[0].name == "岩");
    // 区画を足した写し: generation が変わる。戻すと前の区画の写し (版も前のまま)。
    const auto grown = GrowTerrain(before, 1, 0, 0, 0);
    CHECK(grown.has_value());
    if (!grown) return;
    TerrainStore::Replace(*s, *grown);
    CHECK(s->generation != generation && s->data.size.chunksX == 3);
    TerrainStore::Replace(*s, before);
    CHECK(s->data.chunks == before.chunks);
    // 書くと、版の違う区画だけ (戻した後なので全部) ファイルに書く。
    Parts parts;
    int writes = 0;
    TerrainStore::Write(*s, Collect(parts, &writes));
    CHECK(writes == 4);
    writes = 0;
    TerrainStore::Write(*s, Collect(parts, &writes));
    CHECK(writes == 0);
}

RM_TEST(TerrainLarge_OverviewAndPlaceholder) {
    const TerrainData t = Hilly(2, 3);
    const TerrainOverview o = MakeOverview(t);
    CHECK(o.width == 2 * (kChunkCells / kOverviewStep) + 1 && o.depth == 3 * (kChunkCells / kOverviewStep) + 1);
    CHECK(o.heights.size() == static_cast<size_t>(o.width * o.depth));
    // 代わりの区画: 粗い点の上は元の高さ (16 ビットに丸めた)、間は直線で混ぜた値 (元に近い)。
    const auto c = PlaceholderChunk(t.size, o, 1, 2);
    CHECK(c && c->width == 65 && c->depth == 65 && c->version != 0 && c->holes.empty() && c->layers.empty());
    if (!c) return;
    const float exact = t.Point(64 + 16, 128 + 32);
    CHECK(std::fabs(c->heights[static_cast<size_t>(32 * c->width + 16)] - exact) < 0.01f);
    float worst = 0;
    for (int j = 0; j < c->depth; ++j) {
        for (int i = 0; i < c->width; ++i) worst = std::max(worst, std::fabs(c->heights[static_cast<size_t>(j * c->width + i)] - t.Point(64 + i, 128 + j)));
    }
    CHECK(worst < 3.f);  // (なだらかな起伏: 粗い点の間でも 3 m より近い)
}

RM_TEST(TerrainLarge_BakedPartsStreamNearestFirst) {
    const TerrainData t = Hilly(4, 4);
    CHECK(!StreamWhenBaked(t.size) && StreamWhenBaked({1.f, 33, 32, -10.f, 60.f}));
    const std::string head = WriteBakedTerrainHeader(t);
    std::string err;
    bool split = false;
    const auto placeholder = ReadBakedTerrain(head, &err, &split);
    CHECK(placeholder && split && placeholder->chunks.size() == 16);
    CHECK(ReadBakedTerrain(WriteBakedTerrain(t), &err, &split) && !split);
    // 焼いた区画: 往復・別の区画の大きさ・壊れた物。
    const std::string one = WriteBakedChunk(t, *t.chunks[5]);
    const auto back = ReadBakedChunk(one, t.size, 1, 1);
    CHECK(back && back->heights == t.chunks[5]->heights);
    CHECK(!ReadBakedChunk(one, t.size, 3, 3));  // (東北の端の区画は 65 x 65 点)
    CHECK(!ReadBakedChunk("RMTERR", t.size, 1, 1));
    // ゲーム: 見出しを読むと代わりの区画で始まり、Stream がカメラに近い区画から差し替える。
    Parts parts;
    for (const auto& c : t.chunks) parts[{c->x, c->z}] = WriteBakedChunk(t, *c);
    TerrainStore store;
    const AssetRef ref{"0123456789abcdef0123456789abcd15"};
    const TerrainStore::Reader read = ReadFrom(head, parts);
    StoredTerrain* s = store.Get(ref, read, nullptr, 0.0, false);
    CHECK(s && !s->editable && s->waiting.size() == 16);
    if (!s) return;
    const uint64_t far = s->data.chunks[15]->version;
    // 時間の枠が 0 でも 1 つは読む: 一番近い区画 (2, 0) の真ん中にカメラ。
    const Vec2 focus{2.5f * 64.f, 0.5f * 64.f};
    CHECK(TerrainStore::Stream(*s, read, focus, 0.0) == 1);
    CHECK(s->waiting.size() == 15 && s->data.chunks[2]->heights == t.chunks[2]->heights && s->data.chunks[15]->version == far);
    // スクリプトが変える所: その区画を先に読む (Stream が覚えた読み方で)。
    CHECK(s->streamRead.part != nullptr);
    TerrainStore::LoadAround(*s, {3.5f * 64.f, 3.5f * 64.f}, 10.f);
    CHECK(s->waiting.size() == 14 && s->data.chunks[15]->heights == t.chunks[15]->heights);
    CHECK(TerrainStore::Stream(*s, read, focus, 10.0) == 14 && s->waiting.empty() && !s->streamRead.part);
    CHECK(SameHeights(s->data, t));
    CHECK(TerrainStore::Stream(*s, read, focus, 10.0) == 0);
}

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 平らな地形 (高さ 0)。
TerrainData Flat(int chunksX, int chunksZ) {
    TerrainSize size;
    size.chunksX = chunksX;
    size.chunksZ = chunksZ;
    size.low = -50.f;
    size.high = 150.f;
    TerrainData t = NewTerrain(size, "土");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        std::fill(c->heights.begin(), c->heights.end(), 0.f);
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return t;
}

// 節の四角 (点の番号。終わりを含まない)。
struct Rect {
    int x0, z0, x1, z1, level;
};
Rect RectOf(const PatchPick& p) { return {p.x, p.z, p.x + p.quads * p.step, p.z + p.quads * p.step, p.level}; }

// 選んだ節が地形のマスを 1 回ずつ覆う (重ならず・隙間なく)。
bool CoversOnce(const TerrainData& t, const std::vector<PatchPick>& picks) {
    const int w = t.PointsX() - 1, d = t.PointsZ() - 1;
    std::vector<int> covered(static_cast<size_t>(w * d), 0);
    for (const PatchPick& p : picks) {
        const Rect r = RectOf(p);
        for (int z = r.z0; z < std::min(r.z1, d); ++z) {
            for (int x = r.x0; x < std::min(r.x1, w); ++x) ++covered[static_cast<size_t>(z * w + x)];
        }
    }
    return std::all_of(covered.begin(), covered.end(), [](int c) { return c == 1; });
}

// 辺を分け合うとなりどうしの段の違いの一番大きな物。
int WorstNeighbourGap(const std::vector<PatchPick>& picks) {
    int worst = 0;
    for (size_t a = 0; a < picks.size(); ++a) {
        for (size_t b = a + 1; b < picks.size(); ++b) {
            const Rect p = RectOf(picks[a]), q = RectOf(picks[b]);
            const bool sideX = (p.x1 == q.x0 || q.x1 == p.x0) && p.z0 < q.z1 && q.z0 < p.z1;
            const bool sideZ = (p.z1 == q.z0 || q.z1 == p.z0) && p.x0 < q.x1 && q.x0 < p.x1;
            if (sideX || sideZ) worst = std::max(worst, std::abs(p.level - q.level));
        }
    }
    return worst;
}

const PatchPick* PickAt(const std::vector<PatchPick>& picks, int x, int z) {
    for (const PatchPick& p : picks) {
        const Rect r = RectOf(p);
        if (x >= r.x0 && x < r.x1 && z >= r.z0 && z < r.z1) return &p;
    }
    return nullptr;
}

}  // namespace

// CDLOD: 段の数・箱 (区画を変えたら作り直した物と同じ)・近いほど細かい・となりの段の違いは 1 まで・隙間なく覆う・寄せの距離。
RM_TEST(Cdlod_NearIsFineFarIsCoarseAndTheTerrainIsCovered) {
    TerrainData t = Hilly(8, 8);  // 512 マス: 段 0..4
    PatchBounds b = BuildPatchBounds(t);
    CHECK(b.levels == 5 && b.level[0].nodesX == 16 && b.level[4].nodesX == 1 && b.level[1].nodesX == 8);
    // 区画を変える: 箱を作り直した物と同じ。
    auto c = std::make_shared<TerrainChunk>(*t.chunks[9]);
    c->heights[100] = 55.f;
    c->version = NextChunkVersion();
    t.chunks[9] = std::move(c);
    UpdatePatchBounds(b, t, 9);
    const PatchBounds fresh = BuildPatchBounds(t);
    bool same = true;
    for (int l = 0; l < b.levels; ++l) same = same && b.level[static_cast<size_t>(l)].low == fresh.level[static_cast<size_t>(l)].low &&
                                              b.level[static_cast<size_t>(l)].high == fresh.level[static_cast<size_t>(l)].high;
    CHECK(same && b.level[4].high[0] >= 55.f);
    // 透視: 角の近くから見る。
    LodView v;
    v.eye = {10.f, 30.f, 10.f};
    v.pixelsPerMeter = 500.f;
    v.detail = 2.f;
    const space3d::Frustum all{};  // (面が無い: どの箱も見える)
    const std::vector<PatchPick> picks = SelectPatches(b, t, {0, 0, 0}, v, all);
    CHECK(!picks.empty() && CoversOnce(t, picks) && WorstNeighbourGap(picks) <= 1);
    const PatchPick* close = PickAt(picks, 10, 10);
    const PatchPick* distant = PickAt(picks, 500, 500);
    CHECK(close && distant && close->level == 0 && distant->level >= 2 && distant->step == (1 << distant->level));
    if (close) CHECK(close->morphStart < close->morphEnd && Near(close->morphEnd, PatchRange(t, v, 0)));
    CHECK(PatchRange(t, v, 1) == 2.f * PatchRange(t, v, 0) && PatchRange(t, v, 0) >= 2.f * 32.f * 1.4142f);
    // 同じ所を、もっと細かく (ずれを小さく) 見ると節が増える。
    LodView fine = v;
    fine.detail = 0.25f;
    CHECK(SelectPatches(b, t, {0, 0, 0}, fine, all).size() > picks.size());
    // 地形を置いた場所を足す: 同じ所から見れば同じ選び方。
    LodView moved = v;
    moved.eye = {110.f, 25.f, -190.f};
    CHECK(SelectPatches(b, t, {100.f, -5.f, -200.f}, moved, all).size() == picks.size());
}

// 「細かさ」を大きくしても、範囲は節の対角線の 2 倍より短くならない (となりの段の違いを 1 までにするため)。ふつうの画面の
// 大きさでは既定の 2 px でもうその下限なので、32 でも同じ節になる (ROADMAP 18: 三角形の数が同じなのは正しい)。
RM_TEST(Cdlod_CoarseDetailStopsAtTheCrackFreeFloor) {
    const TerrainData t = Hilly(8, 8);
    const PatchBounds b = BuildPatchBounds(t);
    const space3d::Frustum all{};
    LodView v;
    v.eye = {10.f, 30.f, 10.f};
    v.pixelsPerMeter = 0.5f * 800.f * 1.732f;  // (縦 800 px・縦の視野 60 度)
    const float minRange = 2.f * 32.f * t.size.cell * 1.4142136f;
    LodView coarse = v;
    v.detail = 2.f;
    coarse.detail = 32.f;
    CHECK(Near(PatchRange(t, v, 0), minRange, 0.01f) && Near(PatchRange(t, coarse, 0), minRange, 0.01f));
    const std::vector<PatchPick> picks = SelectPatches(b, t, {0, 0, 0}, v, all);
    const std::vector<PatchPick> coarsePicks = SelectPatches(b, t, {0, 0, 0}, coarse, all);
    CHECK(picks.size() == coarsePicks.size() && WorstNeighbourGap(coarsePicks) <= 1);
    LodView fine = v;
    fine.detail = 0.25f;  // (下限より細かい側は効く)
    CHECK(PatchRange(t, fine, 0) > minRange && SelectPatches(b, t, {0, 0, 0}, fine, all).size() > picks.size());
}

// 画面の外の節は選ばない。平行投影は 1 つの段で全部 (寄せない)。高さの絵の中身。
RM_TEST(Cdlod_FrustumOrthographicAndHeightPicture) {
    const TerrainData t = Hilly(8, 8);
    const PatchBounds b = BuildPatchBounds(t);
    LodView v;
    v.eye = {-500.f, 30.f, -500.f};
    v.pixelsPerMeter = 500.f;
    const space3d::Mat4 away = space3d::Perspective(20.f, 1.f, 0.1f, 5000.f) * space3d::LookAt(v.eye, {-1000.f, 30.f, -1000.f}, {0, 1, 0});
    CHECK(SelectPatches(b, t, {0, 0, 0}, v, space3d::FrustumOf(away)).empty());
    // 地形の中から東を見る: 北の節は外す。
    v.eye = {10.f, 30.f, 10.f};
    const space3d::Mat4 east = space3d::Perspective(20.f, 1.f, 0.1f, 5000.f) * space3d::LookAt(v.eye, {600.f, 30.f, 10.f}, {0, 1, 0});
    const auto seen = SelectPatches(b, t, {0, 0, 0}, v, space3d::FrustumOf(east));
    CHECK(!seen.empty());
    CHECK(seen.size() < SelectPatches(b, t, {0, 0, 0}, v, space3d::Frustum{}).size() && !PickAt(seen, 10, 400) && PickAt(seen, 300, 10));
    // 平行投影: 1 m = 1 ピクセルなら、格子の 1 マス 8 点 (8 ピクセル = 細かさ 2 x 4) の段 3 で全部。
    LodView ortho;
    ortho.orthographic = true;
    ortho.pixelsPerMeter = 1.f;
    ortho.detail = 2.f;
    const auto flat = SelectPatches(b, t, {0, 0, 0}, ortho, space3d::Frustum{});
    CHECK(flat.size() == 4 && CoversOnce(t, flat));
    for (const PatchPick& p : flat) CHECK(p.level == 3 && !(p.morphStart < p.morphEnd));
    // 地形の絵の高さ (2048 マスまでは粗い絵 = 全部の点): 点ごとの 16 ビット (区画の四角と全体が同じ)。穴のある地形だけ穴の列 (255)。
    TerrainData holed = t;
    auto c = std::make_shared<TerrainChunk>(*holed.chunks[5]);
    c->holes.assign(c->heights.size(), 0);
    c->holes[3] = 1;
    c->version = NextChunkVersion();
    holed.chunks[5] = std::move(c);
    CHECK(!AnyHoles(t) && AnyHoles(holed));
    std::vector<uint16_t> heights;
    std::vector<uint8_t> holes, first, second;
    const MapLayout l = LayoutOf(t);
    CHECK(l.stride == 1 && !l.paged && l.coarseX == 513 && l.coarseZ == 513);
    PackCoarse(t, l, {0, 0, l.coarseX, l.coarseZ}, false, heights, holes, first, second);
    CHECK(heights.size() == 513u * 513u && holes.empty());
    CHECK(heights[static_cast<size_t>(200 * 513 + 300)] == Quantize(t.Point(300, 200), t.size.low, t.size.high));
    CHECK(heights[static_cast<size_t>(512 * 513 + 512)] == Quantize(t.Point(512, 512), t.size.low, t.size.high));
    PackCoarse(holed, l, {0, 0, l.coarseX, l.coarseZ}, true, heights, holes, first, second);
    const PointRect r = ChunkPointRect(holed, 5);
    CHECK(holes.size() == heights.size() && holes[static_cast<size_t>(r.z * 513 + r.x + 3)] == 255 && holes[static_cast<size_t>(r.z * 513 + r.x + 4)] == 0);
    std::vector<uint16_t> part;
    std::vector<uint8_t> partHoles;
    std::vector<uint8_t> partFirst, partSecond;
    CHECK(CoarseRectOf(holed, l, 5).x == r.x && CoarseRectOf(holed, l, 5).width == r.width && CoarseRectOf(holed, l, 5).depth == r.depth);
    PackCoarse(holed, l, CoarseRectOf(holed, l, 5), true, part, partHoles, partFirst, partSecond);
    CHECK(part.size() == static_cast<size_t>(r.width * r.depth) && part[70] == heights[static_cast<size_t>((r.z + 1) * 513 + r.x + 6)] && partHoles[3] == 255);
    // 近くの区画の四角。
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    CHECK(ChunksNear(t, 100.f, 100.f, 30.f, x0, z0, x1, z1) && x0 == 1 && x1 == 2 && z0 == 1 && z1 == 2);
    CHECK(!ChunksNear(t, -100.f, 100.f, 30.f, x0, z0, x1, z1) && ChunksNear(t, -10.f, 500.f, 30.f, x0, z0, x1, z1) && x0 == 0 && z0 == 7 && z1 == 7);
}

// スクリプトの筆 (ShapeTerrain): 上げる / 下げるは真ん中で決めた m (1 回の量を超えれば判子を重ねる)、平ら・穴。区画ごとに一番前の写し。
RM_TEST(TerrainLarge_ScriptShapeUsesTheBrushFormulas) {
    TerrainData t = Flat(2, 2);
    const TerrainData before = t;
    const auto swaps = ShapeTerrain(t, BrushTool::Raise, {64.f, 64.f}, 6.f, 2.5f, 0.f, false);
    CHECK(swaps.size() == 4 && swaps[0].index == 0 && swaps[3].index == 3 && swaps[0].before == before.chunks[0]);
    CHECK(Near(t.Point(64, 64), 2.5f, 0.01f) && t.Point(64, 72) == 0.f && t.Point(66, 64) > 0.f && t.Point(66, 64) < 2.5f);
    CHECK(Near(ShapeTerrain(t, BrushTool::Raise, {64.f, 64.f}, 6.f, -1.f, 0.f, false).empty() ? -1.f : t.Point(64, 64), 1.5f, 0.01f));
    CHECK(!ShapeTerrain(t, BrushTool::Flatten, {64.f, 64.f}, 6.f, 1.f, 7.f, false).empty() && Near(t.Point(64, 64), 7.f, 0.01f));
    CHECK(!ShapeTerrain(t, BrushTool::Hole, {64.f, 64.f}, 3.f, 1.f, 0.f, false).empty() && t.Hole(64, 64) && !t.Hole(64, 67));
    CHECK(!ShapeTerrain(t, BrushTool::Hole, {64.f, 64.f}, 3.f, 1.f, 0.f, true).empty() && !t.Hole(64, 64));
    CHECK(ShapeTerrain(t, BrushTool::Paint, {64.f, 64.f}, 3.f, 1.f, 0.f, false).empty());
    CHECK(ShapeTerrain(t, BrushTool::Raise, {-100.f, 64.f}, 3.f, 1.f, 0.f, false).empty());
    CHECK(ShapeTerrain(t, BrushTool::Raise, {64.f, 64.f}, 3.f, 0.f, 0.f, false).empty());
    // 大きな量: 判子は kMaxScriptStamps まで (高さの範囲で止まる)。
    ShapeTerrain(t, BrushTool::Raise, {20.f, 20.f}, 1.f, 1e6f, 0.f, false);
    CHECK(t.Point(20, 20) <= t.size.high && t.Point(20, 20) > 0.f);
}
