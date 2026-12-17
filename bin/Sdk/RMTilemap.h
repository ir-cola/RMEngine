// RMTilemap.h - スクリプト用のタイルマップ (プラグイン ゲーム制作 × タイルマップが提供する)。
//
//   #include "RMTilemap.h"
//   rm::Tilemap ground(rm::Find("地面"));                       // タイルの層のエンティティ
//   rm::Cell c = ground.CellAt(rm::Transform2D(self).WorldPosition());
//   rm::Tile t = ground.Get(c);                                  // t.Empty() で空
//   if (ground.HasTag(c, "壊せる")) ground.Erase(c);             // 壊せる壁
//   ground.Set(c, ground.TileNamed("宝箱・開いた"));              // 名前を付けたタイルに替える
//   ground.Set(c, rm::Tile(1, 3, 2));                            // 絵の元 1 の 3 列 2 行
//   ground.Paint(c, "草");                                       // オートタイルの種類で (まわりも選び直す)
//   ground.Fill({0, 0}, {9, 0}, t);
//   int hard = ground.Int(c, "かたさ");                           // 独自データ (Bool / Int / Number / Text)
//   rm::Vec2 p = ground.CellCenter(c);                           // マス -> ワールド
//
// 書き換えは Play のコピーの中だけ (■ で消える)。当たり・ナビ・描画はすぐ付いてくる。ゲームのセーブに
// 残すには、層のエンティティに部品「セーブする」を付ける (変えた区画だけがセーブに入る)。
#pragma once

#include "RM.h"
#include "RMTilemapAbi.h"

#include <cstdlib>
#include <string>

namespace rm {

// マス (Y が上)。
struct Cell {
    int x = 0, y = 0;
    bool operator==(const Cell&) const = default;
    Cell operator+(Cell o) const { return {x + o.x, y + o.y}; }
};

// タイル 1 枚の値 (0 = 空)。反転のビットは Get した値に残る。
struct Tile {
    uint32_t value = 0;
    Tile() = default;
    explicit Tile(uint32_t v) : value(v) {}
    // 絵の元 `source` (1〜255) の列 `column`・行 `row`。
    Tile(int source, int column, int row)
        : value(static_cast<uint32_t>(column & 0xFF) | (static_cast<uint32_t>(row & 0xFF) << 8) | (static_cast<uint32_t>(source & 0xFF) << 16)) {}
    bool Empty() const { return Source() == 0; }
    int Source() const { return static_cast<int>((value >> 16) & 0xFF); }
    int Column() const { return static_cast<int>(value & 0xFF); }
    int Row() const { return static_cast<int>((value >> 8) & 0xFF); }
    bool operator==(const Tile&) const = default;
};

// タイルの層 1 つ (エンティティ)。層でないエンティティでは、何も起きず空を返す (Valid())。
class Tilemap {
public:
    explicit Tilemap(Entity layer) : entity_(layer), api_(Part<RmTilemapApi>(RM_PART_TILEMAP, RM_PART_TILEMAP_VERSION)) {}
    bool Valid() const { return api_ && api_->has(Api()->ctx, entity_.id) != 0; }

    // ワールドの点のあるマス (層が無ければ (0, 0))。
    Cell CellAt(Vec2 world) const {
        const float p[2] = {world.x, world.y};
        int32_t out[2] = {0, 0};
        if (api_) api_->cellAt(Api()->ctx, entity_.id, p, out);
        return {out[0], out[1]};
    }
    // マスの真ん中 (ワールド)。
    Vec2 CellCenter(Cell c) const {
        const int32_t k[2] = {c.x, c.y};
        float out[2] = {0, 0};
        if (api_) api_->cellCenter(Api()->ctx, entity_.id, k, out);
        return {out[0], out[1]};
    }

    Tile Get(Cell c) const {
        const int32_t k[2] = {c.x, c.y};
        return Tile(api_ ? api_->get(Api()->ctx, entity_.id, k) : 0u);
    }
    // 置く (空のタイル: 消す)。値が変わったら true。
    bool Set(Cell c, Tile t) const {
        const int32_t k[2] = {c.x, c.y};
        return api_ && api_->set(Api()->ctx, entity_.id, k, t.value) != 0;
    }
    bool Erase(Cell c) const { return Set(c, Tile()); }
    // 2 つの角の間 (両端を含む) を全部 `t` に。
    bool Fill(Cell a, Cell b, Tile t) const {
        const int32_t lo[2] = {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y};
        const int32_t hi[2] = {a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y};
        return api_ && api_->fill(Api()->ctx, entity_.id, lo, hi, t.value) != 0;
    }

    // タイルセットで名前を付けたタイル (無ければ空)。
    Tile TileNamed(const char* name) const { return Tile(api_ ? api_->tileNamed(Api()->ctx, entity_.id, name) : 0u); }
    // マスのタイルの名前 (無ければ "")。
    std::string Name(Cell c) const { return Text(api_ ? api_->name : nullptr, Get(c)); }
    bool HasTag(Cell c, const char* tag) const { return api_ && api_->hasTag(Api()->ctx, entity_.id, Get(c).value, tag) != 0; }

    // 独自データ (タイルの値。無ければ欄の既定値、欄も無ければ fallback)。
    std::string Data(Cell c, const char* field) const {
        if (!api_) return {};
        char buf[256];
        const uint32_t v = Get(c).value;
        const int n = api_->data(Api()->ctx, entity_.id, v, field, buf, sizeof(buf));
        if (n < static_cast<int>(sizeof(buf))) return std::string(buf, static_cast<size_t>(n > 0 ? n : 0));
        std::string s(static_cast<size_t>(n) + 1, '\0');
        api_->data(Api()->ctx, entity_.id, v, field, s.data(), n + 1);
        s.resize(static_cast<size_t>(n));
        return s;
    }
    int Int(Cell c, const char* field, int fallback = 0) const {
        const std::string s = Data(c, field);
        return s.empty() ? fallback : std::atoi(s.c_str());
    }
    float Number(Cell c, const char* field, float fallback = 0) const {
        const std::string s = Data(c, field);
        return s.empty() ? fallback : static_cast<float>(std::atof(s.c_str()));
    }
    bool Bool(Cell c, const char* field, bool fallback = false) const {
        const std::string s = Data(c, field);
        return s.empty() ? fallback : s == "true" || s == "1";
    }

    // オートタイルの種類の名前で塗る (まわりの絵も選び直す)。
    bool Paint(Cell c, const char* kind) const {
        const int32_t k[2] = {c.x, c.y};
        return api_ && api_->paint(Api()->ctx, entity_.id, k, kind) != 0;
    }
    // オートタイルを消して、まわりを選び直す。
    bool Unpaint(Cell c) const { return Paint(c, ""); }
    std::string Kind(Cell c) const { return Text(api_ ? api_->kind : nullptr, Get(c)); }

private:
    std::string Text(int (*get)(void*, uint64_t, uint32_t, char*, int), Tile t) const {
        if (!get) return {};
        char buf[256];
        const int n = get(Api()->ctx, entity_.id, t.value, buf, sizeof(buf));
        if (n < static_cast<int>(sizeof(buf))) return std::string(buf, static_cast<size_t>(n > 0 ? n : 0));
        std::string s(static_cast<size_t>(n) + 1, '\0');
        get(Api()->ctx, entity_.id, t.value, s.data(), n + 1);
        s.resize(static_cast<size_t>(n));
        return s;
    }

    Entity entity_;
    const RmTilemapApi* api_;
};

}  // namespace rm
