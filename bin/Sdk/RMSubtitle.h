// RMSubtitle.h - スクリプト用の字幕 (プラグイン アクセシビリティ が提供する。docs/ACCESSIBILITY.md 2-c)。
//
//   #include "RMSubtitle.h"
//   rm::Subtitle::Show("扉が開いた");                 // 字幕の帯に出す (秒はゲームの設定の「消える秒」)
//   rm::Subtitle::Show("こっちだ!", 3, "隊長");       // 3 秒・話す人つき (遊ぶ人の設定で「隊長: こっちだ!」)
//   rm::Subtitle::Clear();                             // 全部消す
//
// 遊ぶ人が字幕をオフにしていると出ない (Show は false)。同じ文・同じ人を続けて出すと 1 行のまま秒が延びる。
#pragma once

#include "RM.h"
#include "RMSubtitleAbi.h"

#include <string_view>
#include <string>

namespace rm {
namespace Subtitle {
namespace detail {
inline const RmSubtitleApi* Get() {
    static const RmSubtitleApi* api = Part<RmSubtitleApi>(RM_PART_SUBTITLE, RM_PART_SUBTITLE_VERSION);  // エンジンのもの、ずっと
    return api;
}
}  // namespace detail

inline bool Show(std::string_view text, float seconds = 0, std::string_view speaker = {}) {
    const RmSubtitleApi* s = detail::Get();
    return s && s->show(Api()->ctx, std::string(text).c_str(), seconds, std::string(speaker).c_str()) != 0;
}
inline void Clear() {
    if (const RmSubtitleApi* s = detail::Get()) s->clear(Api()->ctx);
}

}  // namespace Subtitle
}  // namespace rm
