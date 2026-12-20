#pragma once
// プロファイラ: 1 フレームのどこに時間がかかったか (docs/DEBUGGING.md 2)。標準ライブラリだけ。
//
//   RM_PROFILE("物理", rm::profile::Category::Systems);      // ここからスコープの終わりまでが 1 区切り
//
// 区切りは入れ子になる。記録していないときは atomic な bool を 1 回読むだけ。記録するのは
// NewFrame を呼んだスレッド (エディターの UI) だけ: ほかのスレッドの仕事は、待っている区切りに入る。
// 直近の kHistory フレームを持つ。GPU の時間は platform/GpuProfiler が後から付ける。

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::profile {

// グラフの色分け。Inherit は親と同じ (一番上なら Editor)。
enum class Category : uint8_t { Inherit, Editor, Scripts, Systems, Draw, Wait };
inline constexpr size_t kCategories = 6;

inline constexpr size_t kHistory = 300;     // 持っておくフレームの数
inline constexpr size_t kMaxSamples = 8000;  // 1 フレームの区切りの数の上限 (超えた分は記録しない)

struct Sample {
    uint32_t name = 0;
    int32_t parent = -1;  // 同じフレームの samples の位置 (-1: 一番上)
    float start = 0;      // フレームの始まりからの ms
    float ms = 0;
};
struct GpuSample {
    uint32_t name = 0;
    float start = 0;  // GPU のフレームの始まりからの ms
    float ms = 0;
};
// そのフレームに起きたこと (Note): 名前と量 (回数・バイト・ms など。同じ名前は足す)。
struct Happening {
    uint32_t name = 0;
    float amount = 0;
    int count = 0;  // Note を呼んだ回数
};
struct Frame {
    uint64_t number = 0;
    float intervalMs = 0;  // このフレームの始まりから次の始まりまで
    std::vector<Sample> samples;
    std::vector<GpuSample> gpu;
    std::vector<Happening> notes;  // 起きたこと (名前の番号の順)
    float gpuMs = -1;  // GPU のフレーム全部 (-1: まだ / 分からない)
    bool truncated = false;
};

// 名前の番号 (同じ名前は同じ番号。カテゴリーは最初に決めたもの)。どのスレッドからでも。
uint32_t Intern(std::string_view name, Category category = Category::Inherit);
std::string NameOf(uint32_t name);
Category CategoryOf(uint32_t name);

inline std::atomic<bool> g_recording{false};
inline bool Recording() { return g_recording.load(std::memory_order_relaxed); }
// 記録を始める / やめる (持っている履歴は残る)。
void SetRecording(bool on);
void Clear();

// 各フレームの始めに、記録するスレッドで呼ぶ: 前のフレームを閉じて履歴に入れ、新しいのを始める
// (区切りが 1 つも無かったフレームは入れない)。今のフレームの番号を返す (記録していなければ 0)。
uint64_t NewFrame();
// 直近のフレーム (古い順)。記録するスレッドだけで読む。
const std::deque<Frame>& History();
// GPU の結果 (何フレームか遅れて届く) を、そのフレームに付ける。
void AttachGpu(uint64_t frame, float totalMs, std::vector<GpuSample> samples);

// このフレームに起きたことを記録する (シェーダーを作った・ファイルを読んだ・作業スレッドの結果を受け取った・物理を
// 何段進めた など。ときどき長くなるコマの原因を探す: docs/FIX_LIST.md 5-g)。どのスレッドからでも (ほかのスレッドの物は、
// 記録するスレッドのその時のフレームに入る)。記録していないときは atomic な bool を 1 回読むだけ。`amount` は足す。
void Note(uint32_t name, float amount = 1);
inline void Note(std::string_view name, float amount = 1) {
    if (Recording()) Note(Intern(name), amount);
}

// 区切りの始まりと終わり (ふつうは Scope / RM_PROFILE を使う)。Begin の返り値を End に渡す
// (0: 記録していない)。
uint64_t Begin(uint32_t name);
void End(uint64_t token);

class Scope {
public:
    explicit Scope(uint32_t name) : token_(Recording() ? Begin(name) : 0) {}
    // 名前が実行時に決まる区切り (スクリプトの型、システム)。記録していないときは番号も作らない。
    Scope(std::string_view name, Category category) : token_(Recording() ? Begin(Intern(name, category)) : 0) {}
    ~Scope() {
        if (token_) End(token_);
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    uint64_t token_;
};

// この間は記録しない (プロファイラを見せる窓を描く間)。
class Suppress {
public:
    Suppress();
    ~Suppress();
    Suppress(const Suppress&) = delete;
    Suppress& operator=(const Suppress&) = delete;
};

// --- 見せるためのまとめ (純粋: テストする) -------------------------------------------------------
// 同じ親の下の同じ名前をまとめた木。children は時間の多い順。
struct Node {
    uint32_t name = 0;
    int parent = -1;
    int depth = 0;
    float ms = 0;
    float selfMs = 0;  // 子の分を除いた時間
    int calls = 0;
    std::vector<int> children;
};
struct Tree {
    std::vector<Node> nodes;
    std::vector<int> roots;  // 時間の多い順
};
Tree BuildTree(const Frame& frame);
// いくつかのフレームを合わせた木: ms と selfMs は 1 フレームあたり、calls も 1 フレームあたり (四捨五入。
// 1 回でもあれば 1 以上)。
Tree BuildTree(std::span<const Frame* const> frames);
// カテゴリーごとの時間 (自分だけの時間を、親から引き継いだカテゴリーに足す)。[Category の値] = ms。
struct ByCategory {
    float ms[kCategories] = {};
};
ByCategory Categories(const Frame& frame);
// 区切りの深さ (0 = 一番上)。samples と同じ数。
std::vector<int> Depths(const Frame& frame);

// 計った区間のまとめの行 (「計測:」の行: エディターの Play の計測 tools/bench_play.ps1 と、書き出したゲームの --bench で同じ形)。
// Head: コマの数・1 コマの時間 (wallMs: 計った時間をコマの数で割ったもの)・GPU・コマの間の中央 / 99% / 一番長い。
// Body: GPU の区切り (測れたコマの平均) と、区切りの木 (0.05 ms より短い物と、深すぎる物は出さない) と、起きたこと
// (Note。コマあたり) と、一番長いコマの木と、長いコマ (SlowFrames) ごとの内訳 (木の上の段・記録の外の時間・起きたこと)。
std::vector<std::string> ReportHead(std::span<const Frame* const> frames, int frameCount, double wallMs);
std::vector<std::string> ReportBody(std::span<const Frame* const> frames);
// 木だけ (head: 各行の頭に付ける文字)。
std::vector<std::string> ReportTree(const Tree& tree, std::string_view head);
// 長いコマ: コマの間が中央の 1.5 倍と中央 + 3 ms の両方を超えた物 (長い順に多くて `most` 個。返すのは frames の位置を古い順)。
std::vector<size_t> SlowFrames(std::span<const Frame* const> frames, size_t most);
// フレームの中で、一番上の区切りに入っていない時間 (ms。区切りの外: 窓の知らせ・OS が別の仕事をしていた など)。
float Unrecorded(const Frame& frame);

}  // namespace rm::profile

#define RM_PROFILE_CAT2(a, b) a##b
#define RM_PROFILE_CAT(a, b) RM_PROFILE_CAT2(a, b)
// 名前が決まっている区切り。番号は 1 回だけ作る。
#define RM_PROFILE(name, category)                                                                      \
    static const uint32_t RM_PROFILE_CAT(rmProfileName, __LINE__) = ::rm::profile::Intern(name, category); \
    const ::rm::profile::Scope RM_PROFILE_CAT(rmProfileScope, __LINE__)(RM_PROFILE_CAT(rmProfileName, __LINE__))
