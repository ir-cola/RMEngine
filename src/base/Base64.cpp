#include "base/Base64.h"

namespace rm {

std::string EncodeBase64(std::span<const uint8_t> b) {
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((b.size() + 2) / 3 * 4);
    for (size_t i = 0; i < b.size(); i += 3) {
        const bool two = i + 1 < b.size(), three = i + 2 < b.size();
        const uint32_t n = (uint32_t{b[i]} << 16) | (two ? uint32_t{b[i + 1]} << 8 : 0u) | (three ? uint32_t{b[i + 2]} : 0u);
        out += kDigits[(n >> 18) & 63];
        out += kDigits[(n >> 12) & 63];
        out += two ? kDigits[(n >> 6) & 63] : '=';
        out += three ? kDigits[n & 63] : '=';
    }
    return out;
}

std::optional<std::vector<uint8_t>> DecodeBase64(std::string_view text) {
    auto value = [](char ch) -> int {
        if (ch >= 'A' && ch <= 'Z') return ch - 'A';
        if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
        if (ch >= '0' && ch <= '9') return ch - '0' + 52;
        if (ch == '+' || ch == '-') return 62;
        if (ch == '/' || ch == '_') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(text.size() / 4 * 3);
    uint32_t acc = 0;
    int bits = 0;
    bool ended = false;
    for (const char ch : text) {
        if (ch == '=') {
            ended = true;
            continue;
        }
        if (ch == '\r' || ch == '\n' || ch == ' ') continue;
        const int v = value(ch);
        if (v < 0 || ended) return std::nullopt;  // base64 ではない、またはパディングの後に何かある
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    if (bits >= 6) return std::nullopt;  // 1 文字だけではバイトにならない
    return out;
}

}  // namespace rm
