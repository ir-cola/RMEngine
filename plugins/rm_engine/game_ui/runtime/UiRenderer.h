#pragma once
// ゲーム UI - 配置した UI (UiLayout.h) を Direct2D と DirectWrite で、ウィンドウがすでに描いている
// デバイスコンテキスト (ゲームのウィンドウ。エディターのゲームビューと UI ビュー) に描く。色は
// ゲーム自身のデータ (エディターのテーマは決して使わない)。日本語は、フォントにない文字を DirectWrite が
// システムのフォントで補って出す。
//
//   画像  その色の長方形、またはその色でティントした絵 (WIC: platform/Image) - 9 スライス が
//         あるときは 9 つの部分で (角は大きさを保ち、真ん中が伸びる)
//   バー  後ろ、次に塗られた部分 (BarFill)
//   文字  DirectWrite: 名前で指定する Windows のフォント、またはゲームのフォントファイル (アセット:
//         .ttf / .otf、メモリから専用のフォントコレクションに読む)。その影、縁取り (まわりに描く)、本体
//
// 入力の部品: 入力欄 (同じエンティティの文字の見た目で、打った文字・案内・選んだ所・IME の変換中の下線・
// 点滅するカーソル。はみ出す文字はカーソルが見えるようにずらす)、スライダー (溝・中身・丸いつまみ)、
// トグル (チェックの箱 / スイッチ)、スクロール (中の物を枠で切り取り、その上にスクロールバー)。
// 場所の計算はどれも UiControls.h (描いた所が触れる所)。
//
// ボタンは自分のエンティティの絵とバーを塗り (今の見た目: ButtonNow - 掛け合わせ、カラー
// マトリックスで置き換える色へ寄せる)、状態で絵を差し替え (ButtonImage)、箱のまわりに縁取りを描き
// (ButtonOutline)、子と一緒にそれらを拡大縮小する (レイアウトで)。

#include "base/BackgroundQueue.h"
#include "base/Ref.h"
#include "platform/Gfx.h"
#include "ui/FrameCache.h"
#include "rm_engine/game_production/runtime/RenderPicture.h"
#include "rm_engine/game_ui/runtime/TextTable.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiVideo.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>

namespace rm::game_ui {

// アセットのバイト列 (エディター: そのファイル。ゲーム: 書き出しが入れたもの - ゲーム制作 × 2D が
// 焼いた画像はヘッダー付き: core/asset/BakedImage.h)。なければ nullopt。
using AssetReader = std::function<std::optional<std::string>(const AssetRef&)>;

class UiRenderer {
public:
    UiRenderer();
    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;
    ~UiRenderer();

    // `tree` を奥から手前へ描く。`toDc` は画面の DIP をデバイスコンテキストのものへ写す。
    void Draw(ID2D1DeviceContext* dc, platform::Gfx& gfx, const UiTree& tree, const Affine& toDc, const AssetReader& asset);
    // ただの長方形 (エディターのゲーム画面の背景)、デバイスコンテキストの DIP で。
    void Fill(ID2D1DeviceContext* dc, const UiBox& box, Color color);
    // 次に描くときに絵とフォントを読み直す (ファイルが変わった)。
    void Forget();
    // 絵を先に用意する: `refs` のうちまだ持っていない絵のファイルを読み (このスレッド)、デコードは作業スレッドで始める。
    // シーンを始めたときに、そのシーンの UI の絵 (隠れている物も: UiPreloadImages) を。後から初めて出る絵 (タイトルの
    // 演出のロゴ) を、出たコマでデコードしない (2026-12-20: 2172 x 724 の絵で 1 コマ 27 ms。docs/FIX_LIST.md 5-g)。
    // 描くときにデコードが終わっていなければ待つ (始まっていなければその場でする): 絵が遅れて出ることは無い。
    void Preload(platform::Gfx& gfx, const std::vector<AssetRef>& refs, const AssetReader& asset);
    // 見た目の効果 (影・発光・ぼかし: Direct2D のエフェクト) を、画面の外の小さな絵に 1 回通しておく。初めて使うコマの準備
    // (2026-12-20: 発光のロゴが出たコマで、2D の描画を送るのが 6 ms ほど長くなった) をシーンの始めに済ませる。
    void Warm(ID2D1DeviceContext* dc, bool shadow, bool glow, bool blur);
    // Preload のデコードが終わった絵を、`dc` のビットマップにする (出る前のコマで: 出たコマで GPU に置かない)。毎フレーム。
    void Adopt(ID2D1DeviceContext* dc, platform::Gfx& gfx);
    // 今持っている絵とフォントのアセットの id (エディター: そのファイルが変わったときだけ Forget する)。
    std::vector<std::string> Loaded() const;
    // ゲームが動いている (エディターの Play、書き出したゲーム): 動画 はそのとき再生する - そうでなければ
    // 最初の絵で止まり、音もなし。
    void SetPlaying(bool playing);
    // 動画を最初から (次に描くときに開き直す): Play を始めたとき・やめたとき (エディターでは同じレンダラーを
    // 次の Play でも使うので、前の Play の続きや終わりの絵にならないように)。
    void ResetVideos();
    // ツリーの何かが自分で動く (動画、虹色): 毎フレーム描き直す。
    static bool Animates(const UiTree& tree);
    // 画像のファイルのピクセルでの大きさ (0, 0: まだ読んでいない / 絵ではない)。
    Vec2 ImageSize(const AssetRef& ref) const;
    // 映す絵 (.rmrt) の GPU の絵 (画像にそれを選んだもの: カメラが今描いた絵。null: 色の四角)。
    void SetLivePictures(game_production::PictureTargets* pictures) { live_ = pictures; }
    // スクロールの枠の外にはみ出した物も薄く描く (UI タブ: 並べるときに見えるように)。
    void SetShowClipped(bool on) { showClipped_ = on; }
    // 文字 (UI) の「文字の表のキー」を引く表と言語 (docs/LANGUAGE_DIALOG.md)。null: キーを見ず、いつも「文字」を出す。
    void SetLanguage(const TextBook* book, std::string language) {
        book_ = book;
        language_ = std::move(language);
    }
    // 直前の Draw での、影・発光・ぼかしのある物の数: その場でエフェクトに通した・取っておいた絵で描いた・今取っておいた。
    struct EffectStats {
        int filtered = 0, reused = 0, baked = 0;
    };
    const EffectStats& LastEffects() const { return effectStats_; }

private:
    struct Decoding;  // 先に始めた絵のデコード (UiRenderer.cpp)
    struct Picture {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        uint32_t width = 0, height = 0;  // ファイルのピクセル
        bool tried = false;
        bool live = false;  // 映す絵 (絵は毎回 live_ から)
        std::shared_ptr<Decoding> decoding;  // Preload が始めたデコード (描くときに受け取る)
    };
    struct Font {
        Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;
        std::wstring family;
        bool tried = false;
        size_t hash = 0;  // 作ったときのファイルのバイト列の (Forget: 変わったときだけ作り直す)
    };

    void Begin(ID2D1DeviceContext* dc);
    // `gfx` のデバイスが前と違えば (初めて・GPU を作り直した)、前のデバイスで作った物を捨てる。
    void SameDevice(platform::Gfx& gfx);
    ID2D1SolidColorBrush* Brush(Color c);
    const Picture* PictureOf(platform::Gfx& gfx, const AssetRef& ref, const AssetReader& asset);
    // `p` のデコードを受け取り (終わっていなければ待つ・始まっていなければここでする)、ビットマップにする。
    void Take(Picture& p, const std::string& guid, platform::Gfx& gfx);
    const Font* FontOf(platform::Gfx& gfx, const AssetRef& ref, const AssetReader& asset);
    IDWriteTextFormat* Format(platform::Gfx& gfx, const std::wstring& family, IDWriteFontCollection* collection, float size, bool bold, bool italic);
    void DrawImage(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    void DrawPiece(ID2D1Bitmap* bitmap, const D2D1_RECT_F& src, const UiBox& dst, const Affine& full, const UiPaint& paint);
    void DrawOutline(const UiNode& n, const Affine& full, const UiStroke& stroke);
    // UI-5 (見た目): 形を作るもの - 背景、画像、バー、文字 - をそのまま描くか、影・ぼかし・光の
    // 元になるコマンドリストに描く (Direct2D の Shadow と GaussianBlur エフェクト)。
    void DrawBody(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    void DrawVideo(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    // 色の 1 つに対する今の 虹色 (UiRainbow のそのフラグ) と、それを付けた色 (alpha は保つ)。
    std::optional<Color> RainbowFor(const UiNode& n, bool UiRainbow::* part) const;
    static Color Rainbowed(Color c, const std::optional<Color>& rainbow);
    // `paint`: 薄くなった割合 (UiNode::alpha) を掛ける前の色。
    void DrawWithEffects(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    // 影・発光・ぼかしの絵 (`source` をエフェクトに通した物。`dc` で描く)。描かない・作れない: null。`k`: 1 単位が何 DIP か。
    struct Filters {
        Microsoft::WRL::ComPtr<ID2D1Effect> shadow, glow, blur;
        void Let();  // 通した絵を手放す
    };
    static Microsoft::WRL::ComPtr<ID2D1Image> Filtered(ID2D1DeviceContext* dc, Microsoft::WRL::ComPtr<ID2D1Effect>& slot, ID2D1Image* source, float deviation,
                                                       const Color* color);
    // 取っておいた影・発光・ぼかし (2026-12-23。docs/FIX_LIST.md 5-i): 見た目を決める物が 2 コマ続けて同じなら、エフェクトに
    // 通した絵をビットマップにし、同じ間はそれを描く (計った数も 5-i)。
    struct EffectLook;
    struct EffectCache;
    bool LookOf(const UiNode& n, const D2D1_MATRIX_3X2_F& m, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint, EffectLook& out);
    bool Bake(EffectCache& e, const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    void DrawBaked(const EffectCache& e, const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    // DrawBody を記録したコマンドリスト (作れない: null。描き先は元に戻す)。
    Microsoft::WRL::ComPtr<ID2D1CommandList> RecordBody(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset, const UiPaint& paint);
    void FillShape(const UiNode& n, const Affine& full, Color color);
    void DrawBorder(const UiNode& n, const Affine& full, const UiStroke& stroke);
    void DrawBevel(const UiNode& n, const Affine& full, bool inset);
    bool OutlineText(platform::Gfx& gfx);
    void DrawText(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset);
    void DrawFocus(const UiNode& n, const Affine& full);
    void DrawNode(const UiNode& n, const Affine& toDc, platform::Gfx& gfx, const AssetReader& asset);
    void DrawInput(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset);
    void DrawSlider(const UiNode& n, const Affine& full, const UiPaint& paint);
    void DrawToggle(const UiNode& n, const Affine& full, const UiPaint& paint);
    void DrawScrollBars(const UiNode& n, const Affine& full);
    void DrawKeyboard(const UiNode& n, const Affine& full, platform::Gfx& gfx, const AssetReader& asset);
    // そのノードを切り取るスクロールの枠 (上の全部) で切り取る / 戻す (軸に沿った切り取り: 回した枠は
    // それを囲む四角。数を返す)。
    int PushClips(const UiTree& tree, int clip, const Affine& toDc);
    void PopClips(int count);

    ID2D1DeviceContext* dc_ = nullptr;
    ID2D1DeviceContext* owner_ = nullptr;  // brush_ と tint_ を作ったコンテキスト
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<ID2D1Effect> tint_;
    Filters filters_;      // dc_ のもの
    Filters bakeFilters_;  // bakeDc_ のもの
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> bakeDc_;  // 取っておく絵を描く (dc_ の切り取りがかからないように別の物)
    std::unordered_map<uint64_t, std::unique_ptr<EffectCache>> effects_;  // エンティティ x 2 + 枠の外の薄い分 (ghost_)
    bool ghost_ = false;
    EffectStats effectStats_;
    // コマンドリストへの記録: 描いたブラシとエフェクトを (コピーでなく) そのまま持つので、描くたびに
    // 専用のものを使う (リストを描くまでここに保つ)。
    bool fresh_ = false;
    // 並べた文字 (DrawText。並べ方を決めるものを並べたバイト列ごと)。DirectWrite の物は GPU に無いので、デバイスが変わっても使える。
    ui::FrameCache<std::string, Microsoft::WRL::ComPtr<IDWriteTextLayout>> layouts_{120, 1024};
    bool playing_ = false;
    bool showClipped_ = false;
    game_production::PictureTargets* live_ = nullptr;
    const TextBook* book_ = nullptr;
    std::string language_;
    double time_ = 0;  // seconds (虹色)
    struct Video {
        std::unique_ptr<VideoPlayer> player;
        bool failed = false;  // 1 度だけ知らせた
        bool seen = false;    // このフレームに描いた (描かれなかったものは止まる)
    };
    std::unordered_map<std::string, Video> videos_;  // エンティティとアセットごと
    std::vector<Microsoft::WRL::ComPtr<IUnknown>> keep_;
    Microsoft::WRL::ComPtr<IDWriteRenderingParams> outlineText_;  // 文字を輪郭で描く設定 (OutlineText)
    bool outlineTried_ = false;
    std::unordered_map<std::string, Picture> pictures_;  // アセット ID ごと
    std::unordered_map<std::string, Font> fonts_;        // アセット ID ごと
    std::map<std::tuple<std::wstring, IDWriteFontCollection*, float, bool, bool>, Microsoft::WRL::ComPtr<IDWriteTextFormat>> formats_;
    uint64_t generation_ = 0;  // ビットマップ・ブラシ・エフェクトを作った platform::Gfx::Generation
    Microsoft::WRL::ComPtr<IUnknown> fontLoader_;  // IDWriteInMemoryFontFileLoader (ファクトリーに登録)
    std::unique_ptr<BackgroundQueue> decoder_;     // Preload のデコード (初めて頼んだときに作る。1 本)
    size_t decoding_ = 0;                          // decoding を持つ絵の数 (0: Adopt は何もしない)
    Microsoft::WRL::ComPtr<IDWriteFactory> loaderFactory_;
};

}  // namespace rm::game_ui
