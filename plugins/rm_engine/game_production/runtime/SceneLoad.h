#pragma once
// シーンを裏で読む (docs/SCENE_LOADING.md 3 章): 裏のスレッドがシーンのファイルを読んで JSON にし、それが指すアセット
// (とその先のファイル) のバイト列をメモリーに置く。表 (ゲームのスレッド) はそれから Scene を作り (Pump)、描く / 鳴らす
// プラグインが GPU に上げる・音を開く (Prepare: 1 フレームに使う時間を区切る)。読み終わったシーンは Take で受け取る。
// 切り替えるのは今までどおり 1 か所 (Scripts.h の SwitchAskedScene): ここは読むだけ。
//
//   ホスト (エディターの Play / 書き出したゲーム)       ここ
//     SetHost (読む関数: 裏から同時に呼んでよい物)
//     Request(index)                               ─▶  頼みを並べる。1 度に 1 つ、裏のスレッド (std::jthread) で読む
//     毎フレーム Pump                              ─▶  読み終えた物から Scene を作る・次の頼みを始める
//     毎フレーム Prepare(準備の関数, 4 ms)         ─▶  GameDrawer::Prepare・PlayServices::Prepare を時間まで
//     Status / Take                               ─▶  SwitchAskedScene が読み終わるまで幕を止めて待つ
//     ■ / ゲームの終了 / 切り替え: Clear / Drop      ─▶  読みかけを捨てる (スレッドは止めて待つ)
//
// 裏のスレッドは Scene を作らない (部品の既定値はスクリプトの DLL のコードが作る: 表で)。Play 中のシーン・スクリプト・
// GPU にも触らない。純粋な所 (進み具合・アセットの id を集める) は tests/TestSceneLoading.cpp。

#include "base/Json.h"
#include "base/Ref.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::game_production {

// 準備の締め切りに使う時計 (秒。steady_clock)。
inline double LoadClock() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// 1 フレームに準備 (GPU に上げる・音を開く) に使う既定の時間 (秒)。読み込み中の画面のアニメーションや BGM が止まらない。
inline constexpr double kPrepareBudget = 0.004;

// 描く / 鳴らすプラグインの準備が言う、そのシーンの物をいくつ用意したか (total のうち done)。
struct PrepareCount {
    size_t done = 0, total = 0;
    bool Done() const { return done >= total; }
    PrepareCount& operator+=(const PrepareCount& o) {
        done += o.done;
        total += o.total;
        return *this;
    }
};

// 進み具合のもと (純粋: テストする)。読む物の数は読むうちに増える (アセットの先のファイルが分かる)。
struct LoadCounts {
    size_t read = 0, toRead = 1;          // 裏: 読んだファイル / 読むと分かったファイル (シーンのファイルが 1)
    bool built = false;                    // 表: Scene を作った
    size_t prepared = 0, toPrepare = 0;    // 表: 準備した物 / 準備する物 (作るまでは分からない)
    bool ready = false;                    // 読み終わった (切り替えられる)
};
// 0..1 (読み終わった: 1)。`before` (前のフレームに見せた値) より小さくならない。
float LoadFraction(const LoadCounts& c, float before);

// シーン (や Prefab・マテリアル) の JSON が指すアセットの id (小文字の 16 進 32 桁の文字)。見つけた順に 1 回ずつ。
std::vector<std::string> AssetIdsInDoc(const json::Value& v);

// RuntimeRegistry の口: 中身は PreloadFilesInfo (static)。アセットのバイト列が、描く / 鳴らすときにさらに読むゲームの中の
// ファイル (書き出したゲーム: 焼いたモデルの絵 "Baked/<id>/0.dds" …)。裏のスレッドから呼ぶ (純粋に: 何も書き換えない)。
inline constexpr char kPreloadFilesPoint[] = "rm_engine.game_production.preload_files";
struct PreloadFilesInfo {
    void (*files)(std::string_view bytes, std::vector<std::string>& out) = nullptr;
};
// 出ている全部に尋ねる (重なりは除く)。
std::vector<std::string> PreloadFilesOf(const RuntimeRegistry& registry, std::string_view bytes);

// ホストが渡す、シーンを読む道。read / asset / file / deps は裏のスレッドから呼ぶ (同時に呼んでよい物。ログは書かない)。
// ready と build は表 (ゲームのスレッド)。
struct SceneLoadHost {
    // 頼んだとき: すでに中身がある (エディターの開いているシーン: 今の内容)。nullopt: read で読む。
    std::function<std::optional<json::Value>(size_t index)> ready;
    // index 番目のシーンのファイルを読み、Scene::Load に渡す形の JSON にする。warnings は表がコンソールに出す。
    std::function<std::optional<json::Value>(size_t index, std::string* error, std::vector<std::string>& warnings)> read;
    // アセットのバイト列 (先に読んでおく。null: 読まない)。ホストの「置き場を先に見る」読み方ではなく、元から読む物。
    std::function<std::optional<std::string>(const AssetRef& ref)> asset;
    // ゲームの中のファイルをパスで (null: 読まない) と、アセットのバイト列がさらに読むファイル (null: なし)。
    std::function<std::optional<std::string>(const std::string& path)> file;
    std::function<void(std::string_view bytes, std::vector<std::string>& out)> deps;
    // JSON から Scene を作る (部品の型を決めて Load。エディターは Prefab を今のファイルに合わせる)。
    std::function<bool(size_t index, const json::Value& doc, Scene& into, std::string* error)> build;
    // コンソールへ (表から呼ぶ。レベル 0 情報 / 1 警告 / 2 エラー)。
    std::function<void(int level, std::string_view text)> log;
};

enum class SceneReady {
    None,     // 頼まれていない
    Waiting,  // 読んでいる (または順番を待っている・準備している)
    Ready,    // 読み終わった: Take で受け取る
    Failed,   // 読めなかった: Take が理由を返す
};

class SceneLoader {
public:
    SceneLoader() = default;
    SceneLoader(const SceneLoader&) = delete;
    SceneLoader& operator=(const SceneLoader&) = delete;
    ~SceneLoader() { Clear(); }

    // 読む道 (前の頼みは全部捨てる)。
    void SetHost(SceneLoadHost host);
    bool HasHost() const { return static_cast<bool>(host_.build); }
    // 裏で読み始める (同じシーンをもう頼んでいれば何もしない)。1 度に 1 つ: 前の頼みを読み終わってから始まる。
    void Request(size_t index);
    SceneReady Status(size_t index) const;
    // 表、フレームごとに: 裏が読み終えた物から Scene を作り、次の頼みを始める。
    void Pump();
    // 表、フレームごとに: 作ったシーンの準備 (GPU に上げる・音を開く) を `budget` 秒まで。`prepare` はそのシーンと
    // 締め切り (LoadClock の秒) を受け取り、いくつ用意したかを返す。空: 準備は無い (作ったら読み終わり)。
    void Prepare(const std::function<PrepareCount(const Scene& scene, double until)>& prepare, double budget = kPrepareBudget);
    // 読み終わったシーンを `into` に移す (Ready のとき true)。Failed なら *error に理由。どちらもその頼みは消える
    // (先に読んだバイト列も: もう GPU に上がっている)。
    bool Take(size_t index, Scene& into, std::string* error);
    // 同期で読む (読み込み中のシーン・いつも読むシーン・Play の始め): 同じ read と build を今ここで呼ぶ (準備はしない:
    // 最初に描くときに読む)。同じシーンの頼みがあれば捨てる。
    bool LoadNow(size_t index, Scene& into, std::string* error);
    // その頼み / 全部を捨てる (読んでいるスレッドは止めて、終わるのを待つ)。
    void Drop(size_t index);
    void DropOthers(size_t index);  // (それ以外の頼み全部)
    void Clear();

    // 裏が先に読んだバイト列 (ホストのアセットを読む所が先に見る)。表からだけ呼ぶ。
    std::optional<std::string> CachedAsset(const std::string& guid) const;
    std::optional<std::string> CachedFile(std::string_view path) const;
    // そのシーンの進み具合 0..1 (頼んでいない: 1)。戻らない。
    float Progress(size_t index) const;
    // 頼みがある (読み終わって受け取られていない物も)。
    bool Busy() const { return !jobs_.empty(); }
    // 最初の、まだ読み終わっていない頼み (nullopt: なし)。
    std::optional<size_t> FirstWaiting() const;

private:
    struct Job {
        size_t index = 0;
        std::optional<json::Value> preset;  // (表が渡した中身: 裏は読まない)
        std::atomic<int> stage{0};          // 0 順番待ち 1 裏で読む 2 裏が読み終えた 3 準備 4 読み終わり 5 失敗
        std::jthread thread;
        // 裏が書く (stage が 2 になってから表が読む)。
        std::optional<json::Value> doc;
        std::string error;
        std::vector<std::string> warnings;
        std::atomic<size_t> read{0}, toRead{1};
        // 先に読んだバイト列 (裏が足す間も表が読む: 鍵を掛ける)。
        mutable std::mutex mutex;
        std::unordered_map<std::string, std::string> assets;  // アセットの id -> バイト列
        std::unordered_map<std::string, std::string> files;   // ゲームの中のパス -> バイト列
        // 表。
        Scene scene;
        PrepareCount prepared;
        bool prepareKnown = false;
        mutable float shown = 0;  // (見せた進み具合: 戻らない)
    };
    static void Work(std::stop_token stop, Job& job, const SceneLoadHost& host);
    void StartNext();
    Job* Find(size_t index) const;

    SceneLoadHost host_;
    std::vector<std::unique_ptr<Job>> jobs_;  // 頼んだ順
};

}  // namespace rm::game_production
