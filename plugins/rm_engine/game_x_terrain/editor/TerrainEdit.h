#pragma once
// ゲーム制作 × 地形 (エディター) - 「地形」タブ (TerrainTab.h) とシーンビューの筆 (TerrainTool.h) が一緒に使うもの
// (docs/TERRAIN.md 6-2〜6-4):
//
//   見え方      選んだ道具と筆の設定 (Editing())。プロジェクトに入れない: 筆の設定はタブの状態としてパネルの配置と一緒に
//               残し (気候の ClimateTabState と同じ)、道具は残さない (開いたときはどれも選ばない)
//   どの地形    選んだエンティティの部品「地形」。選んだ物に無ければ、シーンの最初の (アセットのある) 地形 (FindTarget)
//   中身        置き場 (runtime/TerrainStore.h) の地形をエディターの今の中身で (EditTerrain)。書くのは WriteTerrain
//               (見出しは SetAssetContent: 筆を離したとき・Undo / Redo。編集が終わるとファイルへ。版の変わった区画は
//               すぐ区画のファイル <ファイル>~/x_z.rmchunk へ: 段階 10)
//   Undo        筆 1 回 = 触った区画だけの前と後 (詰めたバイト列: TerrainStrokeCommand)。区画を足す・高さの範囲を変える
//               は地形全体の前と後 (TerrainContentCommand: 解いた地形の写し。区画は同じ写しを指すので、変わった区画の
//               分だけ。段階 10 から)。層の一覧の編集 (足す・消す・欄) も地形全体の前と後
//               (EditTerrainLayers: 同じ欄に打ち続ける間は 1 件)。どれも置き場の区画を差し替えて版を上げる (描く側は
//               同じ道で作り直す)。履歴に積む = 未保存 (憲法 7)

#include "core/UndoHistory.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "editor/plugin/Software.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Heightmap.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rm::game_x_terrain {

// 「地形」タブの筆の設定 (UserSettings に残す。インスペクターには出さない)。
RM_STRUCT()
struct TerrainTabState {
    RM_PROPERTY(Min=0.1, Max=1000) float radius = 8.f;  // 筆の半径 (m)
    RM_PROPERTY(Min=0, Max=1) float strength = 0.4f;    // 強さ
    RM_PROPERTY(Min=0, Max=100) float soft = 70.f;      // 縁のやわらかさ (%)
    RM_PROPERTY() float flatHeight = 0.f;               // 平らにする高さ (m。地形の角の高さから)
    RM_PROPERTY() int layer = 1;                        // 塗る層の番号 (TerrainLayer::id。地形に無ければ 1 つ目の層)
    RM_PROPERTY() int foliage = 1;                      // 塗る・置く草木の番号 (TerrainFoliage::id。地形に無ければ 1 つ目)
};

inline constexpr float kHeightImageWhite = 200.f;  // 高さの絵の白の高さの既定 (m)
// 「地形」タブの「高さの絵」の欄 (段階 9。どこにも残さない: 開き直すと既定に戻る)。
RM_STRUCT()
struct HeightImageSettings {
    RM_PROPERTY(Edit, Label="高さの絵", Tooltip="外の地形ツールが書いた 16 ビットの灰色の絵 (.png) か RAW (.raw / .r16)。絵の上が地形の奥 (+Z)", AssetKind="image,.raw,.r16")
    AssetRef image;
    RM_PROPERTY(Edit, Label="黒の高さ (m)", Tooltip="絵の真っ黒の所の高さ (地形の角から)") float black = 0.f;
    RM_PROPERTY(Edit, Label="白の高さ (m)", Tooltip="絵の真っ白の所の高さ (地形の角から)") float white = kHeightImageWhite;
};

// タブとシーンビューの筆が一緒に見る物 (プログラムに 1 つ)。
struct TerrainEditing {
    TerrainTabState settings;
    HeightImageSettings heightImage;
    reflect::Unknowns unknowns;  // 新しい版のキー (そのまま書き戻す)
    int tool = -1;               // 選んだ道具 (terrain::BrushTool の番号。-1: 無し)
    terrain::BrushSettings Brush() const;
};
TerrainEditing& Editing();

// 編集する地形の部品。
struct TerrainTarget {
    int entity = 0;
    AssetRef asset;  // 空: 部品の欄が空
};
// 選んだエンティティ (最後に選んだ物から) の部品「地形」。選んだ物に無ければ、シーンの順で最初の、アセットのある地形。
std::optional<TerrainTarget> FindTarget(const game_production::Scene& scene, std::span<const int> selection);

// 塗る層: 選んだ層 (Editing().settings.layer) が地形にあればそれ、無ければ 1 つ目の層。層が無い: null。
const terrain::TerrainLayer* PaintLayer(const terrain::TerrainData& t);
// 画面に出す層の名前 (空: 「層 番号」)。
std::wstring LayerName(const terrain::TerrainLayer& layer);

// 塗る・置く草木: 選んだ草木 (Editing().settings.foliage) が地形にあればそれ、無ければ 1 つ目。草木が無い: null。
const terrain::TerrainFoliage* PaintFoliage(const terrain::TerrainData& t);
// 画面に出す草木の名前 (種類のファイルの名前。空: 「草木 番号」)。
std::wstring FoliageName(editor::SoftwareHost& host, const terrain::TerrainFoliage& foliage);
// 草木の種類 (.rmfoliage) の今の中身 (インスペクターの書いていない編集も)。空・読めない: nullopt。
std::optional<terrain::FoliageFile> ReadKind(editor::SoftwareHost& host, const AssetRef& ref);
// 新しい草木の種類の中身 (アセットのパネルの「作成 ▸ 草木の種類」: 木・モデル無し・板 1 x 1 m)。
std::string NewFoliageBytes();

// 置き場の地形 (エディターの今の中身で)。`force`: 今すぐ中身の印を比べる (Undo の命令・筆を始めるとき)。
StoredTerrain* EditTerrain(editor::SoftwareHost& host, const AssetRef& ref, double now, bool force);
// 置き場の今の地形をアセットに書く (見出しは SetAssetContent、版の変わった区画だけ区画のファイルへ)。
void WriteTerrain(editor::SoftwareHost& host, const AssetRef& ref, StoredTerrain& s);
// 地形のファイル `terrainFile` の区画のファイル (<ファイル>~/x_z.rmchunk) を書く道 (フォルダーが無ければ作る)。空のパス: 空。
TerrainStore::PartWriter PartWriterFor(const std::filesystem::path& terrainFile);
// 2 つの地形が同じか (区画の写しが同じ物を指し、見出しが同じ)。
bool SameTerrain(const terrain::TerrainData& a, const terrain::TerrainData& b);

// 層の一覧を変える (足す・消す・名前・マテリアル・繰り返しの大きさ・エリア): 置き場の地形の写しを `change` で変え (false: 何も
// しない)、中身全体の前と後を Undo の 1 件に積む (TerrainContentCommand。`merge` != 0: 同じ欄に打ち続ける間は 1 件)。
void EditTerrainLayers(editor::SoftwareHost& host, const AssetRef& ref, const std::string& label, uint64_t merge,
                       const std::function<bool(terrain::TerrainData&)>& change);

// 高さの絵のファイルを読む (.png などの絵: WIC で 16 ビットの灰色に / .raw・.r16: RAW)。読めない: nullopt と *error (日本語)。
std::optional<terrain::HeightImage> ReadHeightImageFile(const std::filesystem::path& file, std::string* error);
// 地形の高さを 16 ビットの灰色の PNG に (black..white)。作れない: nullopt と *error。
std::optional<std::string> HeightImagePng(const terrain::TerrainData& t, float black, float white, std::string* error);
// 高さの絵から新しい地形 (1 画素 = 1 点・マス 1 m・黒 0 m・白 200 m・高さの範囲は新しい地形と同じ。層 1 つ「土」)。
terrain::TerrainData TerrainFromImage(const terrain::HeightImage& image);

// 新しい地形の中身: 既定の大きさ (8 x 8 区画 = マス 1 m で 512 m 四方・高さ -100〜400 m) に見本の起伏と層 1 つ「土」。
std::string NewTerrainBytes();
// Assets/Terrains/<name>.rmterrain (使われていれば「name 2」…) に新しい地形を書いて、そのアセット。作れない: 空。
// (ファイルは Undo しても残る: Prefab にするのと同じ)
AssetRef CreateTerrainFile(editor::SoftwareHost& host, std::string name);
// 部品「地形」の付いたエンティティ「地形」を作る (追加 ▸ 3D オブジェクト ▸ 地形・タブの「地形を作る」)。既定の大きさ
// (512 m 四方) の地形が原点の真ん中に来るように、角を (-256, 0, -256) に置く。欄は空 (呼ぶ側が入れる)。
int MakeTerrainEntity(game_production::Scene& scene, int parent, size_t index);

// 筆 1 回の Undo: 触った区画だけの前と後 (terrain::PackChunk)。Do / Undo は置き場の区画を差し替えてアセットに書く。
struct ChunkChange {
    int index = 0;  // TerrainData::chunks の中
    std::string before, after;
};
class TerrainStrokeCommand final : public ICommand {
public:
    TerrainStrokeCommand(editor::SoftwareHost& host, AssetRef ref, std::string label, terrain::TerrainSize size, std::vector<ChunkChange> changes)
        : host_(host), ref_(std::move(ref)), label_(std::move(label)), size_(size), changes_(std::move(changes)) {}
    void Do() override { Apply(true); }
    void Undo() override { Apply(false); }
    std::string Label() const override { return label_; }
    size_t Bytes() const override;

private:
    void Apply(bool after);
    editor::SoftwareHost& host_;
    AssetRef ref_;
    std::string label_;
    terrain::TerrainSize size_;  // 積んだときの大きさ (違えば区画を戻さない)
    std::vector<ChunkChange> changes_;
};

// 地形全体の前と後の Undo (区画を足す・高さの範囲を変える・高さの絵・層の一覧)。前と後は解いた地形の写し (区画は
// 変えない写しを指す: 変わった区画の分だけ持つ)。Do / Undo は置き場をその地形にし (TerrainStore::Replace)、アセットに書く
// (版の違う区画だけ区画のファイルへ)。`merge` != 0: 同じ番号の次の命令を取り込む (欄に打つ)。
class TerrainContentCommand final : public ICommand {
public:
    TerrainContentCommand(editor::SoftwareHost& host, AssetRef ref, terrain::TerrainData before, terrain::TerrainData after, std::string label, uint64_t merge = 0)
        : host_(host), ref_(std::move(ref)), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)), merge_(merge) {}
    void Do() override { Set(after_); }
    void Undo() override { Set(before_); }
    std::string Label() const override { return label_; }
    size_t Bytes() const override;
    bool IsNoOp() const override;
    bool CanMergeWith(const ICommand& next) const override {
        const auto* n = dynamic_cast<const TerrainContentCommand*>(&next);
        return n && merge_ != 0 && n->merge_ == merge_ && n->ref_ == ref_;
    }
    bool MergeWith(const ICommand& next) override {
        if (!CanMergeWith(next)) return false;
        after_ = static_cast<const TerrainContentCommand&>(next).after_;
        return true;
    }

private:
    void Set(const terrain::TerrainData& data);
    editor::SoftwareHost& host_;
    AssetRef ref_;
    terrain::TerrainData before_, after_;
    std::string label_;
    uint64_t merge_ = 0;
};

}  // namespace rm::game_x_terrain
