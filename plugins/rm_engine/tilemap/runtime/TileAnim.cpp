#include "rm_engine/tilemap/runtime/TileAnim.h"

#include <cmath>

namespace rm::tilemap {

TileMotion::TileMotion(const Tileset& set) {
    for (const TileInfo& t : set.tiles) {
        if (t.motion.frames.size() < 2 || !(t.motion.framesPerSecond > 0)) continue;
        const TileValue key = MakeTile(t.source, t.column, t.row);
        if (key) clips_[key] = t.motion;
    }
}

bool TileMotion::Moves(TileValue v) const { return clips_.contains(v & ~kFlipMask); }

TileValue TileMotion::At(TileValue v, double time) const {
    const auto it = clips_.find(v & ~kFlipMask);
    if (it == clips_.end() || !std::isfinite(time)) return v;
    const space2d::FrameClip& clip = it->second;
    const int frame = space2d::CellAt(clip, 1, time, clip.loop);  // (frames があるので cellCount は使われない)
    const TileValue at = MakeTile(SourceOf(v), FrameColumn(frame), FrameRow(frame), FlipsOf(v));
    return at ? at : v;
}

std::vector<int> FramesOfRect(int column, int row, int width, int height) {
    std::vector<int> out;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int c = column + x, r = row + y;
            if (c >= 0 && c <= kMaxTileColumn && r >= 0 && r <= kMaxTileRow) out.push_back(PackFrame(c, r));
        }
    }
    return out;
}

}  // namespace rm::tilemap
