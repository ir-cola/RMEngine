#pragma once
// キー付きのチャンクのバイナリ (書き出したゲームの焼いた形: 3D 空間の .rmmesh・地形の .rmterrain)。純粋 (std だけ)。
//
//   <見出し (呼ぶ側が決める)> その後にチャンクが続く: tag (4 文字) + size u64 + size バイトの中身
//
// 数は小さい桁が先 (この PC の並び: x64 のゲームだけが読む)。文字は 長さ u32 + UTF-8 のバイト列。
// 読む側は知らないタグのチャンクを飛ばす (JSON の知らないキーと同じ考え: 古いゲームが新しいファイルを読める)。
// 書く・読む・チャンクを順にたどるのはここ 1 か所 (憲法 2)。

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace rm {

class ByteWriter {
public:
    std::string bytes;
    template <class T>
    void Put(T v) {
        char b[sizeof(T)];
        std::memcpy(b, &v, sizeof(T));
        bytes.append(b, sizeof(T));
    }
    void Str(std::string_view s) {
        Put<uint32_t>(static_cast<uint32_t>(s.size()));
        bytes.append(s);
    }
    // 1 つのチャンク: タグ、サイズ、そして `fill` が書くもの。
    template <class F>
    void Chunk(const char (&tag)[5], F fill) {
        bytes.append(tag, 4);
        const size_t at = bytes.size();
        Put<uint64_t>(0);
        fill();
        const uint64_t size = bytes.size() - at - 8;
        std::memcpy(bytes.data() + at, &size, 8);
    }
};

class ByteReader {
public:
    explicit ByteReader(std::string_view b) : b_(b) {}
    template <class T>
    bool Get(T& v) {
        if (b_.size() < sizeof(T)) return false;
        std::memcpy(&v, b_.data(), sizeof(T));
        b_.remove_prefix(sizeof(T));
        return true;
    }
    bool Str(std::string& s) {
        uint32_t n = 0;
        if (!Get(n) || n > b_.size()) return false;
        s.assign(b_.substr(0, n));
        b_.remove_prefix(n);
        return true;
    }
    // 少なくとも 1 つ `each` バイトある項目の個数 (残りのバイトに収まる数を超えない)。
    bool Count(uint32_t& n, size_t each) { return Get(n) && static_cast<uint64_t>(n) * each <= b_.size(); }
    std::string_view Rest() const { return b_; }

private:
    std::string_view b_;
};

// `rest` の先頭のチャンク 1 つを `tag` と `body` に取り出し、`rest` をその後ろへ進める。
enum class ChunkStep { End, Chunk, Broken };  // End: もう無い / Broken: 途中で切れている
inline ChunkStep NextChunk(std::string_view& rest, std::string_view& tag, std::string_view& body) {
    if (rest.empty()) return ChunkStep::End;
    if (rest.size() < 12) return ChunkStep::Broken;
    tag = rest.substr(0, 4);
    uint64_t size = 0;
    std::memcpy(&size, rest.data() + 4, 8);
    if (size > rest.size() - 12) return ChunkStep::Broken;
    body = rest.substr(12, static_cast<size_t>(size));
    rest.remove_prefix(12 + static_cast<size_t>(size));
    return ChunkStep::Chunk;
}

}  // namespace rm
