// RMPuzzle.h - 箱押しのパズルの計算 (プラグイン ジャンル: パズル が提供する)。面を文字の行から読む・動く (箱を押す)・
// 一手戻す・解けたか・押している間の繰り返し・面がカメラに収まる大きさ。
//
// テンプレートのスクリプト (箱押しの盤) がこれを使う: 同じ式は 1 か所。自分のスクリプトからも使える (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMPuzzle.h"
//   rm::puzzle::Board board;
//   std::string error;
//   if (rm::puzzle::Parse({"#####", "#@$.#", "#####"}, board, &error)) {
//       rm::puzzle::Step step;
//       if (rm::puzzle::TryMove(board, 1, 0, &step) && rm::puzzle::Solved(board)) { /* クリア */ }
//   }
//
// 面の文字 (よくある箱押しの書き方): # 壁、空白 か - か _ 床、. ゴール、$ 箱、* ゴールの上の箱、@ 自分、+ ゴールの上の自分。
// マス目は左上が (0, 0)、x は右へ、y は下へ増える。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace rm::puzzle {

struct Cell {
    int x = 0;
    int y = 0;
    friend bool operator==(Cell a, Cell b) { return a.x == b.x && a.y == b.y; }
};

struct Board {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> walls;  // width * height。1: 壁
    std::vector<Cell> goals;
    std::vector<Cell> boxes;           // 並びは読んだ順のまま (動いても変わらない: 見た目の物と同じ番号)
    Cell player;

    bool Inside(Cell c) const { return c.x >= 0 && c.y >= 0 && c.x < width && c.y < height; }
    bool Wall(Cell c) const { return !Inside(c) || walls[static_cast<size_t>(c.y * width + c.x)] != 0; }
    bool Goal(Cell c) const { return std::find(goals.begin(), goals.end(), c) != goals.end(); }
    // そのマスの箱の番号。無ければ -1。
    int BoxAt(Cell c) const {
        for (size_t i = 0; i < boxes.size(); ++i)
            if (boxes[i] == c) return static_cast<int>(i);
        return -1;
    }
};

// 1 手の記録 (一手戻すため)。
struct Step {
    Cell from;     // 動く前の自分
    int box = -1;  // 押した箱の番号 (-1: 押していない)
    Cell boxFrom;  // 押す前の箱
};

// 文字の行から面を読む。false: 読めない (error に日本語の理由: 自分が 1 人でない・箱が無い・箱とゴールの数が違う)。
inline bool Parse(const std::vector<std::string>& rows, Board& out, std::string* error = nullptr) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    Board b;
    b.height = static_cast<int>(rows.size());
    for (const std::string& r : rows) b.width = std::max(b.width, static_cast<int>(r.size()));
    if (b.width == 0 || b.height == 0) return fail("面が空です");
    b.walls.assign(static_cast<size_t>(b.width * b.height), 0);
    int players = 0;
    for (int y = 0; y < b.height; ++y) {
        const std::string& r = rows[static_cast<size_t>(y)];
        for (int x = 0; x < static_cast<int>(r.size()); ++x) {
            const Cell c{x, y};
            switch (r[static_cast<size_t>(x)]) {
                case '#': b.walls[static_cast<size_t>(y * b.width + x)] = 1; break;
                case '.': b.goals.push_back(c); break;
                case '$': b.boxes.push_back(c); break;
                case '*': b.boxes.push_back(c); b.goals.push_back(c); break;
                case '@': b.player = c; ++players; break;
                case '+': b.player = c; b.goals.push_back(c); ++players; break;
                case ' ': case '-': case '_': break;
                default: return fail("知らない文字があります (# . $ * @ + 空白 だけ使えます)");
            }
        }
    }
    if (players != 1) return fail("自分 (@ か +) は 1 つだけ置きます");
    if (b.boxes.empty()) return fail("箱 ($ か *) がありません");
    if (b.boxes.size() != b.goals.size()) return fail("箱とゴールの数が違います");
    out = std::move(b);
    return true;
}

// 自分を (dx, dy) へ 1 マス動かす。前が箱なら、その先が空いていれば押す。false: 動けない (壁・箱が 2 つ並ぶ・押せない)。
inline bool TryMove(Board& b, int dx, int dy, Step* step = nullptr) {
    if ((dx == 0) == (dy == 0)) return false;  // 上下左右の 1 マスだけ
    const Cell to{b.player.x + dx, b.player.y + dy};
    if (b.Wall(to)) return false;
    Step s{b.player, -1, {}};
    const int box = b.BoxAt(to);
    if (box >= 0) {
        const Cell beyond{to.x + dx, to.y + dy};
        if (b.Wall(beyond) || b.BoxAt(beyond) >= 0) return false;
        s.box = box;
        s.boxFrom = to;
        b.boxes[static_cast<size_t>(box)] = beyond;
    }
    b.player = to;
    if (step) *step = s;
    return true;
}

// TryMove の 1 手を戻す (最後の手から順に)。
inline void Undo(Board& b, const Step& s) {
    if (s.box >= 0 && s.box < static_cast<int>(b.boxes.size())) b.boxes[static_cast<size_t>(s.box)] = s.boxFrom;
    b.player = s.from;
}

// 全部の箱がゴールの上。
inline bool Solved(const Board& b) {
    for (Cell c : b.boxes)
        if (!b.Goal(c)) return false;
    return !b.boxes.empty();
}

// ゴールの上の箱の数。
inline int BoxesOnGoal(const Board& b) {
    int n = 0;
    for (Cell c : b.boxes)
        if (b.Goal(c)) ++n;
    return n;
}

// 壁の内側の床 (自分から壁を通らずに行けるマス)。床の絵を置く所 (壁の外の空白には置かない)。
inline std::vector<Cell> Floor(const Board& b) {
    std::vector<Cell> out;
    if (!b.Inside(b.player)) return out;
    std::vector<unsigned char> seen(static_cast<size_t>(b.width * b.height), 0);
    std::vector<Cell> stack{b.player};
    seen[static_cast<size_t>(b.player.y * b.width + b.player.x)] = 1;
    while (!stack.empty()) {
        const Cell c = stack.back();
        stack.pop_back();
        out.push_back(c);
        const Cell next[4] = {{c.x + 1, c.y}, {c.x - 1, c.y}, {c.x, c.y + 1}, {c.x, c.y - 1}};
        for (Cell n : next) {
            if (b.Wall(n)) continue;
            unsigned char& s = seen[static_cast<size_t>(n.y * b.width + n.x)];
            if (s) continue;
            s = 1;
            stack.push_back(n);
        }
    }
    return out;
}

// マス c の真ん中 (世界の座標。面の真ん中が原点、1 マスは size。y は上が +)。
inline Vec2 CellCenter(const Board& b, Cell c, float size) {
    return {(static_cast<float>(c.x) - (static_cast<float>(b.width) - 1) * 0.5f) * size,
            ((static_cast<float>(b.height) - 1) * 0.5f - static_cast<float>(c.y)) * size};
}

// 面全体と周りの margin (マス) がカメラに収まる「見える大きさ」(縦の半分)。aspect = 画面の幅 / 高さ。
inline float FitSize(const Board& b, float size, float aspect, float margin) {
    const float h = (static_cast<float>(b.height) + margin * 2) * size * 0.5f;
    const float w = (static_cast<float>(b.width) + margin * 2) * size * 0.5f / std::max(aspect, 0.01f);
    return std::max(h, w);
}

// スティック / キーの向き (-1..1) から 1 マスの向き。大きいほうの軸だけ (半分より倒したとき)。false: 倒していない。
inline bool StepDirection(float x, float y, int& dx, int& dy) {
    dx = dy = 0;
    if (std::abs(x) < 0.5f && std::abs(y) < 0.5f) return false;
    if (std::abs(x) >= std::abs(y)) dx = x > 0 ? 1 : -1;
    else dy = y > 0 ? -1 : 1;  // 上に倒す (+) = 上の行 (y が減る)
    return true;
}

// 押している間の繰り返し: 押した時に 1 回、first 秒たつと every 秒ごとに。向きが変わると押し直し。
struct Repeat {
    int dx = 0;
    int dy = 0;
    float held = 0;  // 同じ向きを押している秒
    float next = 0;  // 次に動く held
};

// 今の向き (動いていなければ 0, 0) と dt から、このフレームに 1 手動くか。
inline bool UpdateRepeat(Repeat& r, int dx, int dy, float dt, float first = 0.3f, float every = 0.12f) {
    if (dx == 0 && dy == 0) {
        r = {};
        return false;
    }
    if (dx != r.dx || dy != r.dy) {
        r = {dx, dy, 0, first};
        return true;
    }
    r.held += dt;
    if (r.held >= r.next) {
        r.next += std::max(every, 0.01f);
        return true;
    }
    return false;
}

}  // namespace rm::puzzle
