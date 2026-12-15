#pragma once
// ゲーム制作 × 地形 - 地形の置き場 (docs/TERRAIN.md 4-3): アセットの ID -> 解いた地形。プログラムに 1 つ (Terrains())。
// 地形を描く (TerrainDraw.h) も、エディターの筆と Undo (editor/TerrainEdit.h) も、ここの同じ地形を見る。
//
//   区画       「版ごとの変えない写し」(shared_ptr<const TerrainChunk>)。筆と Undo は新しい写しに差し替える (版が
//              変わる)。描く側は版の変わった区画だけメッシュを作り直す。作業スレッドは写しを持てば、筆と同時でも読める
//   読み直す   エディター (recheck): kLookSeconds ごとにアセットの今の中身の印 (ContentHash) を比べ、前に読んだ /
//              書いた物と違えば読み直す (ファイルが外で変わった・インスペクターで層を変えた)。大きさ (区画の数・マス・
//              高さの範囲) が同じなら、中身の同じ区画は前の写し (版) のままにし、generation も変えない (層だけ変えた
//              ときに、描く側も物理も区画を作り直さない)。大きさが変わったら generation を上げる
//   書く       Write: 今の地形を .rmterrain の JSON に。区画を書く道 (PartWriter) があれば、版の変わった区画だけを
//              区画のファイル (<ファイル>~/x_z.rmchunk) に書き、見出しにはその印 (stamps) だけを書く (段階 10)。無ければ
//              区画を見出しの中に (変わっていない区画は前に作った base64 を使い回す)。知らないキーは書き戻す (憲法 6)。
//              書いた物の印を覚える (自分の書いた物を読み直さない)
//   区画のファイル  見出しを読み直すとき、印が前と同じ区画のファイルは読まない (前の写しのまま: 層だけ変えたときに
//              何千もの区画を読み直さない)。区画のファイルは見出しの印でだけ見る (外で区画のファイルだけを変えても読み直さない)
//   ゲーム     書き出したゲームは焼いた形を 1 回だけ読む (editable = false)。区画を別に焼いた大きい地形は、粗い高さの代わりの
//              区画で始め (waiting)、Stream がカメラに近い区画から時間の枠の中で読んで差し替える (版が変わるので、描く側と
//              物理は同じ道で作り直す)。読んだ区画は捨てない
//   スクリプト Play の間にスクリプトが変えた地形 (段階 10。ScriptTerrain.h) は、変える前の地形 (beforePlay) を覚えておき、
//              Play を止めたら UndoPlayEdits で戻す (ファイルには書かない)
// UI のスレッドだけで使う。10 秒どこからも使われない地形は捨てる (戻ってきたら読み直す)。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include "base/Math.h"

#include <concepts>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_x_terrain {

inline constexpr double kLookSeconds = 0.25;    // エディター: アセットの中身を見直す間隔
inline constexpr double kForgetSeconds = 10.0;  // この間どこからも使われない地形は捨てる

// 中身の印 (FNV-1a を 8 バイトずつ。長さも混ぜる): 前と同じ中身かを、写しを持たずに比べる。
uint64_t ContentHash(std::string_view bytes);

// 地形のアセットと、その区画のファイルを読む方法。`asset` だけの読み方 (関数 1 つ) からも作れる (区画のファイルを
// 読めない: 区画を分けた地形は、読める読み方で読まれるまで無い)。
struct TerrainReader {
    std::function<std::optional<std::string>(const AssetRef&)> asset;
    // 区画 (x, z) のファイルの中身 (エディター: <ファイル>~/x_z.rmchunk の JSON。書き出したゲーム: 焼いた区画)。
    std::function<std::optional<std::string>(const AssetRef&, int x, int z)> part;

    TerrainReader() = default;
    TerrainReader(std::nullptr_t) {}
    TerrainReader(std::function<std::optional<std::string>(const AssetRef&)> a, std::function<std::optional<std::string>(const AssetRef&, int, int)> p)
        : asset(std::move(a)), part(std::move(p)) {}
    template <class F>
        requires(std::invocable<const F&, const AssetRef&> && !std::same_as<std::decay_t<F>, TerrainReader>)
    TerrainReader(F f) : asset(std::move(f)) {}
    explicit operator bool() const { return static_cast<bool>(asset); }
    std::optional<std::string> operator()(const AssetRef& ref) const { return asset ? asset(ref) : std::nullopt; }
};

// 区画 (x, z) のファイルのディスクの上の場所 (エディター: <地形のファイル>~/x_z.rmchunk)。
std::filesystem::path ChunkPartFile(const std::filesystem::path& terrainFile, int x, int z);
// 書き出したゲームの中の焼いた区画のパス ("Baked/<id>.rmterrain~/x_z")。書き出し (editor/Connector.cpp) と同じ。
std::string BakedPartPath(const std::string& guid, int x, int z);
// 区画のファイルを読む方法: `file` (エディター: アセットのファイル) があればその隣のファイル、無ければ `path` (書き出した
// ゲームの中のパス) で焼いた区画。どちらも無い: 空。
std::function<std::optional<std::string>(const AssetRef&, int, int)> PartReader(std::function<std::filesystem::path(const AssetRef&)> file,
                                                                                std::function<std::optional<std::string>(std::string_view)> path);

// 区画 1 つの、書いた形の覚え (TerrainStore::Write が使い回す)。
struct ChunkCache {
    uint64_t version = 0;             // その形を作ったときの区画の版 (0: 作っていない)
    uint64_t stamp = 0;               // 区画のファイルの中身の印 (0: まだ書いていない・区画が見出しの中)
    terrain::TerrainChunkFile file;   // 見出しの中に書く形 (区画を分けて書いたら空)
    reflect::Unknowns unknowns;       // 区画のファイルの知らないキー (書き戻す)
};

struct StoredTerrain {
    std::string guid;
    terrain::TerrainData data;  // 今の地形 (区画は変えない写し: 差し替えて版を上げる)
    uint64_t generation = 0;    // 大きさの違う物を読んだ / 替えたたびに新しい番号 (区画の数と並びが変わったかもしれない)
    uint64_t loads = 0;         // 中身を読んだ / 替えたたびに新しい番号 (筆の途中で中身が替わったら、その筆をやめる)
    bool editable = false;      // .rmterrain の JSON から読んだ (焼いた形には書かない)

    // --- 置き場が使うもの ---
    reflect::Unknowns unknowns;  // 知らないキー (書き戻す)
    std::vector<ChunkCache> files;  // 区画ごと (chunks と同じ並び)
    std::vector<int> waiting;       // 書き出したゲーム: まだ読んでいない区画 (粗い高さの代わりの物。Stream が読む)
    TerrainReader streamRead;       // ... を読む道 (Stream が受けた物を覚える: スクリプトが変える所を先に読む。待つ物が無くなったら捨てる)
    std::optional<terrain::TerrainData> beforePlay;  // Play の間にスクリプトが変えた: 変える前の地形 (UndoPlayEdits が戻す)
    // Play の間にスクリプトが変えた区画 (ゲームの中のナビが、変わった所だけを焼き直すため): 区画ごとに、最後に変えたときの
    // `edits` の値 (0: 変えていない)。chunks と同じ並び (数が違えば作り直す)。後から読んだ区画 (Stream) は数えない。
    std::vector<uint64_t> editedAt;
    uint64_t edits = 0;
    uint64_t hash = 0;  // 最後に読んだ / 書いた中身の印
    bool loaded = false, ok = false, told = false;
    double lookedAt = -1e9, usedAt = 0;
};

class TerrainStore {
public:
    using Reader = TerrainReader;
    using Namer = std::function<std::string(const AssetRef&)>;
    // 区画のファイルを書く (x, z, 中身)。書けない: false。
    using PartWriter = std::function<bool(int x, int z, std::string_view bytes)>;

    // `ref` の今の地形 (初めてなら `read` で読む)。`recheck`: エディター - kLookSeconds ごとに (`force`: 今すぐ) 中身の印を
    // 比べて、違えば読み直す。null: 見つからない・読めない (コンソールにそのわけを 1 度だけ。`name` はその名前)。
    StoredTerrain* Get(const AssetRef& ref, const Reader& read, const Namer& name, double now, bool recheck, bool force = false);
    // もう読んである `ref` の地形 (読まない。無い・読めなかった: null)。読み方の無い所 (アセットを読めない聞き手) が使う。
    StoredTerrain* Loaded(const AssetRef& ref);
    // 中身ごと替える (テスト・区画が見出しの中のバイト列)。読めない: false と *error。
    bool Adopt(const AssetRef& ref, std::string_view bytes, std::string* error);
    // 解いた地形に替える (区画を足す・高さの範囲を変える・層の一覧 と、その Undo / Redo: 区画は同じ写しを指す)。
    // 大きさが変わったら generation を上げる。
    static void Replace(StoredTerrain& s, terrain::TerrainData data);
    // 今の中身を .rmterrain の JSON に。`write` があれば版の変わった区画だけ区画のファイルに書き、見出しには印を (段階 10)。
    // 無ければ区画を見出しの中に (変わっていない区画の base64 は前に作った物)。その印を覚える。
    static std::string Write(StoredTerrain& s, const PartWriter& write = {});
    // 書き出したゲーム: まだ読んでいない区画を、`focus` (地形の角からの x, z (m)) に近い物から読んで差し替える。
    // `budgetSeconds` を使い切ったらやめる (1 つは必ず読む)。読んだ数。
    static int Stream(StoredTerrain& s, const Reader& read, Vec2 focus, double budgetSeconds);
    // まだ読んでいない区画のうち、`at` (地形の角からの x, z (m)) から `radius` m の四角にかかる物を今すぐ読む (スクリプトが
    // 変える前に: 後から読んだ区画で変えた所が消えないように)。読む道が無い: 待つのをやめる (粗い高さのまま変える)。
    static void LoadAround(StoredTerrain& s, Vec2 at, float radius);
    // Play の間にスクリプトが変えた地形を、変える前に戻す (Play を止めたとき)。戻した数。
    int UndoPlayEdits();
    // Get が最後に受けた時刻 (時刻を持たない所 - Undo の命令 - が Get に渡す)。
    double Now() const { return now_; }
    // 全部捨てる (テスト)。
    void Clear() { entries_.clear(); }
    size_t Count() const { return entries_.size(); }

private:
    // `parts`: 区画を分けた見出しで、区画のファイルを読む道が無かった (知らせずに、読める読み方を待つ)。
    static bool Load(StoredTerrain& s, const AssetRef& ref, std::string_view bytes, const Reader& read, std::string* error, bool* parts);
    std::unordered_map<std::string, std::unique_ptr<StoredTerrain>> entries_;  // (unique_ptr: 足しても前の物は動かない)
    double now_ = 0, sweptAt_ = 0;
};

// プログラムに 1 つの置き場。
TerrainStore& Terrains();

}  // namespace rm::game_x_terrain
