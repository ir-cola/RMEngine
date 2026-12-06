#pragma once
// base64 (RFC 4648): バイト列を A-Z a-z 0-9 + / の文字にする・戻す (純粋。std だけ)。
// JSON の文字の中に大きなバイト列を入れるのに使う (地形の高さ: docs/TERRAIN.md 4-2、glTF の data: URI)。
// 作るのも解くのもここ 1 か所 (憲法 2)。テストは tests/TestBase.cpp。

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm {

// 3 バイトを 4 文字に。最後の足りない分は '=' で埋める (いつも 4 の倍数の長さ)。
std::string EncodeBase64(std::span<const uint8_t> bytes);
inline std::string EncodeBase64(std::string_view bytes) {
    return EncodeBase64(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
}

// 解く。URL 用の文字 (- _) も、'=' の無い終わりも、間の改行と空白も受ける。base64 でない文字・
// '=' の後の文字・1 文字だけ余った終わり: nullopt。
std::optional<std::vector<uint8_t>> DecodeBase64(std::string_view text);

}  // namespace rm
