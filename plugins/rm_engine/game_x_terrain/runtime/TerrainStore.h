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
//   書く       Write: 今の地形を .rmterrain の JSON に。変わっていない区画は前に作った base64 を使い回す (全部を
//              作り直さない)。知らないキーは書き戻す (憲法 6)。書いた物の印を覚える (自分の書いた物を読み直さない)
//   ゲーム     書き出したゲームは焼いた形を 1 回だけ読む (editable = false)
// UI のスレッドだけで使う。10 秒どこからも使われない地形は捨てる (戻ってきたら読み直す)。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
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

struct StoredTerrain {
    std::string guid;
    terrain::TerrainData data;  // 今の地形 (区画は変えない写し: 差し替えて版を上げる)
    uint64_t generation = 0;    // 大きさの違う物を読んだ / 替えたたびに新しい番号 (区画の数と並びが変わったかもしれない)
    uint64_t loads = 0;         // 中身を読んだ / 替えたたびに新しい番号 (筆の途中で中身が替わったら、その筆をやめる)
    bool editable = false;      // .rmterrain の JSON から読んだ (焼いた形には書かない)

    // --- 置き場が使うもの ---
    reflect::Unknowns unknowns;  // 知らないキー (書き戻す)
    // 区画ごとのファイルの形 (Write が使い回す): 作ったときの区画の版と、その形。
    std::vector<std::pair<uint64_t, terrain::TerrainChunkFile>> files;
    uint64_t hash = 0;  // 最後に読んだ / 書いた中身の印
    bool loaded = false, ok = false, told = false;
    double lookedAt = -1e9, usedAt = 0;
};

class TerrainStore {
public:
    using Reader = std::function<std::optional<std::string>(const AssetRef&)>;
    using Namer = std::function<std::string(const AssetRef&)>;

    // `ref` の今の地形 (初めてなら `read` で読む)。`recheck`: エディター - kLookSeconds ごとに (`force`: 今すぐ) 中身の印を
    // 比べて、違えば読み直す。null: 見つからない・読めない (コンソールにそのわけを 1 度だけ。`name` はその名前)。
    StoredTerrain* Get(const AssetRef& ref, const Reader& read, const Namer& name, double now, bool recheck, bool force = false);
    // もう読んである `ref` の地形 (読まない。無い・読めなかった: null)。読み方の無い所 (アセットを読めない聞き手) が使う。
    StoredTerrain* Loaded(const AssetRef& ref);
    // 中身ごと替える (区画を足す・高さの範囲を変える と、その Undo / Redo)。読めない: false と *error。
    bool Adopt(const AssetRef& ref, std::string_view bytes, std::string* error);
    // 今の中身を .rmterrain の JSON に (変わっていない区画の base64 は前に作った物)。その印を覚える。
    static std::string Write(StoredTerrain& s);
    // Get が最後に受けた時刻 (時刻を持たない所 - Undo の命令 - が Get に渡す)。
    double Now() const { return now_; }
    // 全部捨てる (テスト)。
    void Clear() { entries_.clear(); }
    size_t Count() const { return entries_.size(); }

private:
    static bool Load(StoredTerrain& s, std::string_view bytes, std::string* error);
    std::unordered_map<std::string, std::unique_ptr<StoredTerrain>> entries_;  // (unique_ptr: 足しても前の物は動かない)
    double now_ = 0, sweptAt_ = 0;
};

// プログラムに 1 つの置き場。
TerrainStore& Terrains();

}  // namespace rm::game_x_terrain
