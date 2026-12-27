#pragma once
// フォントのファイル (.ttf / .otf / .ttc) のバイト列を、PC に入れずにそのまま使えるようにする (DirectWrite)。
// ゲーム UI の文字と、エディターのフォントのプレビューが使う。

#include "platform/Win.h"

#include <dwrite_3.h>
#include <wrl/client.h>

#include <string>
#include <string_view>

namespace rm::platform {

struct FontFile {
    Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;  // null: 読めない
    std::wstring family;                                       // 最初の書体の名前
};

// 読み込む係。作ったフォントを使っている間は、これも持っておく。
class FontFiles {
public:
    FontFiles() = default;
    ~FontFiles();
    FontFiles(const FontFiles&) = delete;
    FontFiles& operator=(const FontFiles&) = delete;
    FontFile Load(IDWriteFactory* factory, std::string_view bytes);

private:
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> loader_;  // factory_ に登録し、一緒に手放す
    Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
};

}  // namespace rm::platform
