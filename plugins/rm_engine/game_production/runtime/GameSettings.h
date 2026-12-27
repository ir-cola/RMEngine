#pragma once
// 作っているゲームの設定 (プロジェクトに保存する。書き出したゲームが後で読む)。
// ここに 1 回書くだけ: 保存・読み込み・インスペクター・Undo はこの行たちから作る (rmgen)。

#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Accessibility.h"
#include "rm_engine/game_production/runtime/GameSettingParts.h"
#include "rm_engine/game_production/runtime/Transition.h"

#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

RM_ENUM(Label="表示のしかた")
enum class ScreenMode {
    RM_ITEM(Label="ウィンドウで表示") Windowed,
    RM_ITEM(Label="フルスクリーン") Fullscreen,
    RM_ITEM(Label="枠なしの全画面") Borderless,
};

RM_STRUCT(Label="画面")
struct DisplaySettings {
    RM_PROPERTY(Edit, Label="幅", Min=320, Max=7680) int width = 1280;
    RM_PROPERTY(Edit, Label="高さ", Min=240, Max=4320) int height = 720;
    RM_PROPERTY(Edit, Label="表示のしかた") ScreenMode mode = ScreenMode::Windowed;
    RM_PROPERTY(Edit, Label="垂直同期", Tooltip="画面の書き換えに合わせて描きます (ちらつきを防ぐ)") bool vsync = true;
    // ゲームの UI が避けるべき所 (テレビの端、ノッチ): 画面の DIPs で、各辺から。
    // UI ビューの目安。キャンバスはこの中に自分を並べてもよい (キャンバス「セーフエリアの中に」)。
    RM_PROPERTY(Edit, Label="セーフエリア (左・上)", Tooltip="画面の左と上の縁から内側へ、UI を置かない幅 (DIP)。UI のビューに補助線が出ます", Min=0, Max=4000) Vec2 safeAreaTopLeft{0, 0};
    RM_PROPERTY(Edit, Label="セーフエリア (右・下)", Tooltip="画面の右と下の縁から内側へ、UI を置かない幅 (DIP)", Min=0, Max=4000) Vec2 safeAreaBottomRight{0, 0};
};

// ゲームが動いている間にビルドしたスクリプトを使うとき (設計 BluePrint 20-c)。
RM_ENUM(Label="Play 中のスクリプト")
enum class ScriptReload {
    RM_ITEM(Label="Stop で反映 (Play 中は前のまま)") AtStop,
    RM_ITEM(Label="すぐ入れ替える (値は引き継ぎ、OnReloaded を呼ぶ)") AtOnce,
};

// スクリプトの実行順の 1 行: 小さい番号が先に動く。載っていない型は 0 (その中は名前順)。
RM_STRUCT(Label="スクリプトの実行順")
struct ScriptOrderEntry {
    RM_PROPERTY(Edit, Label="スクリプト", Tooltip="スクリプトの型の名前 (C++ の名前。例: PlayerController)") std::string type;
    RM_PROPERTY(Edit, Label="順番", Tooltip="小さいほど先に動きます。一覧に無いスクリプトは 0 です") int order = 0;
};

// --- Input: 名前つきのアクション (スクリプトは rm::Input::Down("Jump") と聞き、キーは決して使わない) ---
// 押したり動かしたりできるもの。キーやマウスのボタンの値は Windows の仮想キーコード
// (GetAsyncKeyState)。ゲームパッドは 0x100 から (runtime/Input.cpp: Xbox のパッドは XInput、
// PlayStation・Switch・ほかのパッドは Windows.Gaming.Input で読む)。名前 ("Space"、"PadA" ...) で保存する。
// パッドのボタンは「場所」の名前で、どの種類のパッドでも同じ (名前は Xbox のもの): PadA = 4 つの
// ボタンの下、PadB = 右、PadX = 左、PadY = 上。LB / RB = L1 / R1 (L / R)、LT / RT = L2 / R2 (ZL / ZR)、
// PadBack = セレクト (View / Create / −)、PadStart = スタート (Menu / Options / ＋)。
// それぞれの種類での表示 (×、○ ...): ControlLabel (Input.h)。
RM_ENUM(Label="入力")
enum class InputControl {
    RM_ITEM(Label="(なし)") None = 0,
    RM_ITEM(Label="マウスの左ボタン") MouseLeft = 0x01,
    RM_ITEM(Label="マウスの右ボタン") MouseRight = 0x02,
    RM_ITEM(Label="マウスの中ボタン") MouseMiddle = 0x04,
    RM_ITEM(Label="マウスの戻るボタン") MouseX1 = 0x05,
    RM_ITEM(Label="マウスの進むボタン") MouseX2 = 0x06,
    Backspace = 0x08,
    Tab = 0x09,
    Enter = 0x0D,
    Shift = 0x10,
    Ctrl = 0x11,
    Alt = 0x12,
    Escape = 0x1B,
    Space = 0x20,
    PageUp = 0x21,
    PageDown = 0x22,
    End = 0x23,
    Home = 0x24,
    RM_ITEM(Label="← (矢印)") Left = 0x25,
    RM_ITEM(Label="↑ (矢印)") Up = 0x26,
    RM_ITEM(Label="→ (矢印)") Right = 0x27,
    RM_ITEM(Label="↓ (矢印)") Down = 0x28,
    Insert = 0x2D,
    Delete = 0x2E,
    RM_ITEM(Label="0") D0 = 0x30,
    RM_ITEM(Label="1") D1,
    RM_ITEM(Label="2") D2,
    RM_ITEM(Label="3") D3,
    RM_ITEM(Label="4") D4,
    RM_ITEM(Label="5") D5,
    RM_ITEM(Label="6") D6,
    RM_ITEM(Label="7") D7,
    RM_ITEM(Label="8") D8,
    RM_ITEM(Label="9") D9,
    A = 0x41, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    F1 = 0x70, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    // 英語のキーボードの 1 の左 (VK_OEM_3)。日本語のキーボードでは @ のキーが同じコード (2026-12-10: デバッグコンソールの既定)。
    RM_ITEM(Label="` (日本語のキーボードは @)") Backquote = 0xC0,
    RM_ITEM(Label="パッドの下のボタン (Xbox A・PS ×・Switch B)") PadA = 0x100,
    RM_ITEM(Label="パッドの右のボタン (Xbox B・PS ○・Switch A)") PadB,
    RM_ITEM(Label="パッドの左のボタン (Xbox X・PS □・Switch Y)") PadX,
    RM_ITEM(Label="パッドの上のボタン (Xbox Y・PS △・Switch X)") PadY,
    RM_ITEM(Label="パッドの L1 (LB・L)") PadLB,
    RM_ITEM(Label="パッドの R1 (RB・R)") PadRB,
    RM_ITEM(Label="パッドのセレクト (View・Create・−)") PadBack,
    RM_ITEM(Label="パッドのスタート (Menu・Options・＋)") PadStart,
    RM_ITEM(Label="パッドの左スティックの押し込み") PadLeftThumb,
    RM_ITEM(Label="パッドの右スティックの押し込み") PadRightThumb,
    RM_ITEM(Label="パッドの十字キーの上") PadUp,
    RM_ITEM(Label="パッドの十字キーの下") PadDown,
    RM_ITEM(Label="パッドの十字キーの左") PadLeft,
    RM_ITEM(Label="パッドの十字キーの右") PadRight,
    RM_ITEM(Label="パッドの L2 (LT・ZL。0〜1)") PadLT,
    RM_ITEM(Label="パッドの R2 (RT・ZR。0〜1)") PadRT,
    RM_ITEM(Label="パッドの左スティックの左右 (-1〜1)") PadLeftStickX,
    RM_ITEM(Label="パッドの左スティックの上下 (-1〜1)") PadLeftStickY,
    RM_ITEM(Label="パッドの右スティックの左右 (-1〜1)") PadRightStickX,
    RM_ITEM(Label="パッドの右スティックの上下 (-1〜1)") PadRightStickY,
    // スティックの向きごと (0〜1。ボタンのように使う: UIUp やメニュー。-1〜1 の軸は動かすためのもの -
    // 軸をそのまま割り当てると、反対へ倒しても rm::Input::Down が「押している」になる)。
    RM_ITEM(Label="パッドの左スティックを上へ (0〜1)") PadLeftStickUp,
    RM_ITEM(Label="パッドの左スティックを下へ (0〜1)") PadLeftStickDown,
    RM_ITEM(Label="パッドの左スティックを左へ (0〜1)") PadLeftStickLeft,
    RM_ITEM(Label="パッドの左スティックを右へ (0〜1)") PadLeftStickRight,
    RM_ITEM(Label="パッドの右スティックを上へ (0〜1)") PadRightStickUp,
    RM_ITEM(Label="パッドの右スティックを下へ (0〜1)") PadRightStickDown,
    RM_ITEM(Label="パッドの右スティックを左へ (0〜1)") PadRightStickLeft,
    RM_ITEM(Label="パッドの右スティックを右へ (0〜1)") PadRightStickRight,
};

// アクションを動かす 1 つのもの。その値 (ボタン: 0 か 1、スティック: -1..1) に `scale` をかける。
RM_STRUCT(Label="割り当て")
struct InputBinding {
    RM_PROPERTY(Edit, Label="入力") InputControl control = InputControl::None;
    RM_PROPERTY(Edit, Label="向き", Min=-1, Max=1, Tooltip="軸の値に掛けます。左・下に動かすキーは -1、右・上は 1") float scale = 1;
};

// アクション: スクリプトが使う名前と、それを動かすもの。rm::Input::Down / Pressed / Released:
// 割り当てのどれかが 0.5 以上 (どちら向きでも)。rm::Input::Axis: すべてを足して -1..1 に切る。
RM_STRUCT(Label="入力のアクション")
struct InputAction {
    RM_PROPERTY(Edit, Label="名前", Tooltip="スクリプトは rm::Input::Down や rm::Input::Axis にこの名前を渡して使います (大文字と小文字は別)") std::string name;
    RM_PROPERTY(Edit, Label="割り当て", Tooltip="キー・マウスのボタン・ゲームパッドをいくつでも") std::vector<InputBinding> bindings;
    RM_PROPERTY(Edit, Label="切り替えにできる", Tooltip="遊ぶ人が「押しっぱなし ↔ 切り替え」(プラグイン「アクセシビリティ」) で、押すたびにオン / オフにできます (しゃがむ・走る・狙う。押し続けるのがつらい人のため)")
    bool toggleable = false;
};

// 新しいゲームが最初に持つ一覧 (MoveX / MoveY: 矢印、WASD、左スティック、パッドの十字。
// Jump。Fire。そしてゲーム UI の UIUp / UIDown / UILeft / UIRight / UISubmit / UICancel - Input.h)。
std::vector<InputAction> DefaultInputActions();

// ゲーム UI の決定と戻る (名前が UI で始まるアクション) を、パッドのどのボタンで読むか。割り当ては
// 下 (UISubmit = PadA) で決定・右 (UICancel = PadB) で戻る。右で決定するパッドは、UI のアクション
// だけ下と右を入れ替えて読む (ジャンプなど、ほかのアクションは入れ替えない)。キーボードは変わらない。
RM_ENUM(Label="決定ボタン")
enum class ConfirmButton {
    RM_ITEM(Label="自動 (Switch のパッドだけ右の A で決定)") Auto,
    RM_ITEM(Label="いつも下のボタンで決定 (Xbox A・PS ×)") Lower,
    RM_ITEM(Label="いつも右のボタンで決定 (Xbox B・PS ○・Switch A)") Right,
};

// パッドのボタンをどの種類の名前で見せるか (rm::Input::ControlLabel: × ○ □ △ / A B X Y)。
RM_ENUM(Label="ボタンの表示")
enum class PadStyle {
    RM_ITEM(Label="自動 (つないだパッドのとおり)") Auto,
    RM_ITEM(Label="Xbox (A B X Y)") Xbox,
    RM_ITEM(Label="PlayStation (× ○ □ △)") PlayStation,
    RM_ITEM(Label="Switch (B A Y X)") Switch,
};

// --- グローバル変数: ゲーム全体の値 (シーンを切り替えても残る。rm::Save がそれを書く)。
// スクリプトは Global::score として使う (この一覧から書かれるヘッダー: GlobalsHeader)。
RM_ENUM(Label="変数の型")
enum class GlobalType {
    RM_ITEM(Label="真偽 (bool)") Bool,
    RM_ITEM(Label="整数 (int)") Int,
    RM_ITEM(Label="小数 (float)") Float,
    RM_ITEM(Label="文字 (std::string)") String,
    RM_ITEM(Label="Vec2") Vec2,
    RM_ITEM(Label="Vec3") Vec3,
};

RM_STRUCT(Label="グローバル変数")
struct GlobalVariable {
    RM_PROPERTY(Edit, Label="名前", Tooltip="スクリプトからは Global::名前 で使います (英字・数字・_。数字から始めない)") std::string name;
    RM_PROPERTY(Edit, Label="型") GlobalType type = GlobalType::Int;
    RM_PROPERTY(Edit, Label="初めの値", Tooltip="型に合わせて書きます: 真偽は true / false、数は 0 や 1.5、文字はそのまま、Vec2 / Vec3 は 1, 2, 3。空なら 0 (空の文字)") std::string initial;
};

// ゲームの音の大きさ (それぞれ 0..1 - 大きくすると、音そのものより大きくなる)。音 プラグイン
// (rm_engine/game_x_audio) が使う。スクリプトはゲームの動いている間に変えてよい (rm::Audio::SetVolume)。
RM_STRUCT(Label="音量")
struct AudioVolumes {
    RM_PROPERTY(Edit, Label="全体", Min=0, Max=2, Step=0.01, Tooltip="ゲームの音すべてに掛かります") float master = 1;
    RM_PROPERTY(Edit, Label="BGM", Min=0, Max=2, Step=0.01, Tooltip="BGM として鳴らす音 (音源の「鳴らす先」が BGM・rm::Audio::PlayMusic)") float music = 1;
    RM_PROPERTY(Edit, Label="効果音", Min=0, Max=2, Step=0.01, Tooltip="BGM でない音すべて") float effects = 1;
};

// 立体音響 (HRTF。docs/AUDIO_MIXER.md 9 章)。音 プラグイン (rm_engine/game_x_audio) が使う。スクリプトは遊ぶ人の設定で変えてよい
// (rm::Audio::SetHrtf)。
RM_ENUM(Label="立体音響")
enum class HrtfSetting {
    RM_ITEM(Label="自動 (ヘッドホンのとき)") Auto,
    RM_ITEM(Label="いつも") On,
    RM_ITEM(Label="使わない") Off,
};

RM_STRUCT(Label="立体音響")
struct SpatialSoundSettings {
    RM_PROPERTY(Edit, Label="使う", Tooltip="ヘッドホンで上下・前後からも聞こえるようにします (HRTF)。自動: Windows が出す先をヘッドホンと言うときだけ (スピーカーでは変に聞こえるため)。遊ぶ人の設定画面からはスクリプトの rm::Audio::SetHrtf で") HrtfSetting use = HrtfSetting::Auto;
    RM_PROPERTY(Edit, Label="同時に掛ける数", Min=1, Max=128, Tooltip="立体音響を同時に掛ける音の数の上限。大きく聞こえる順に選び、ほかは左右に振るだけにします (1 つごとに計算が重くなります)") int voices = 32;
};

// ゲームの中の言語 (docs/LANGUAGE_DIALOG.md)。ゲーム UI (rm_engine/game_ui) が使う: 文字 (UI) の「文字の表のキー」・
// スクリプトの rm::Lang・会話。エディターの画面の言語 (Tr) とは別の物。
RM_STRUCT(Label="言語")
struct LanguageSettings {
    RM_PROPERTY(Edit, Label="言語の一覧", Tooltip="ゲームが出せる言語の記号 (ja・en・zh-Hans など)。上が先: 文字の表に今の言語の文が無いときは、この順に次の言語の文を出します")
    std::vector<std::string> list{"ja", "en"};
    RM_PROPERTY(Edit, Label="最初の言語", Tooltip="遊ぶ人がまだ言語を選んでいないときの言語 (一覧の記号)。空: Windows の言語 (一覧に無ければ一覧の 1 つ目)。遊ぶ人が選んだ言語 (rm::Lang::Set) はセーブの所の language.json に残ります")
    std::string start;
    RM_PROPERTY(Edit, Label="文字の表", Tooltip="ゲームの文字の表 (.rmtext。アセットのパネルの右クリック →「作成」→「文字の表」、またはパネル「文字の表」で作ります)。同じキーが 2 つの表にあるときは上の表の物",
                AssetKind=".rmtext")
    std::vector<AssetRef> tables;
};

// デバッグコンソール (プラグイン「デバッグコンソール」rm_engine/debug_console。docs/DEBUG_CONSOLE.md)。プラグインが無いときも
// 書かれたまま持つ (音量・言語と同じく、ゲーム全体の設定はここに置く)。
RM_STRUCT(Label="デバッグコンソール")
struct DebugConsoleSettings {
    RM_PROPERTY(Edit, Label="開くキー", Tooltip="Play 中と、書き出しで「デバッグコンソールを入れる」にしたゲームで、デバッグコンソールを開く・閉じるキー。開いている間、キーボードはゲームに届きません")
    InputControl key = InputControl::Backquote;
};

// フォトモード (docs/NEXT_DESIGN.md 19-3・PhotoMode.h): 時間を止め、自由なカメラで撮る。決まったキーで動かす (移動 WASD・
// 見回す 右ドラッグ・寄る ホイール・撮る Space・UI を隠す H・戻る Esc。パッドは左右のスティック・LT / RT・A・Y・B)。
RM_STRUCT(Label="フォトモード")
struct PhotoModeSettings {
    RM_PROPERTY(Edit, Label="使う", Tooltip="オン: Play 中と書き出したゲームで、開くキーでフォトモードに入れます (時間を止め、自由なカメラで撮る)。スクリプトの rm::Photo::Enter でも入れます")
    bool enabled = false;
    RM_PROPERTY(Edit, Label="開くキー", Tooltip="フォトモードに入る・出るキー。入っている間、キーボードはゲームに届きません", ShowIf="enabled")
    InputControl key = InputControl::P;
    RM_PROPERTY(Edit, Label="開くパッドのボタン", Tooltip="フォトモードに入る・出るパッドのボタン", ShowIf="enabled")
    InputControl pad = InputControl::PadBack;
    RM_PROPERTY(Edit, Label="カメラが離れてよい距離", Tooltip="フォトモードを始めた時のカメラの位置から、これより遠くへは動けません (3D は m、2D はシーンの単位)。0: どこまでも", Min=0, Max=100000, Step=0.5, ShowIf="enabled")
    float maxDistance = 10;
    RM_PROPERTY(Edit, Label="動く速さ", Tooltip="1 秒に動く距離 (3D は m。2D は見える大きさの何倍か)。Shift・パッドの左スティックの押し込みで 3 倍", Min=0.01, Max=1000, Step=0.1, ShowIf="enabled")
    float moveSpeed = 3;
};

// 画質 (docs/LOD.md 2-d): 3D のモデルの自動の LOD の全体の細かさと、遊ぶ人に選ばせるか (遊ぶ人の物は options.json の "graphics":
// game_x_3d/runtime/GraphicsOptions.h)。
RM_STRUCT(Label="画質")
struct GraphicsSettings {
    RM_PROPERTY(Edit, Label="全体の細かさ (LOD)", Min=0.5, Max=2, Step=0.05, Tooltip="3D のモデルを遠くで粗い段 (LOD) に切り替える距離に掛けます。2: 細かい段を 2 倍遠くまで・0.5: 粗い段を 2 倍近くから")
    float lodDetail = 1;
    RM_PROPERTY(Edit, Label="遊ぶ人に画質を選ばせる", Tooltip="オン: 遊ぶ人の設定 (セーブの所の options.json) の画質 (低 0.5・中 1・高 2) を全体の細かさに使います。遊ぶ人がまだ選んでいなければ上の値")
    bool playerChooses = false;
    RM_PROPERTY(Edit, Label="描く細かさ (3D) (%)", Min=50, Max=100, Step=1, Tooltip="3D の絵を画面の縦横の何 % の大きさで描いて引き伸ばすか。下げると GPU が軽くなり、ぼやけます (50: 塗るピクセルは 4 分の 1)。ゲーム UI と 2D は画面の大きさのまま。遊ぶ人が選んでいなければこの値 (上の「遊ぶ人に画質を選ばせる」がオフでも、スクリプトの rm::Options::SetRenderScale で変えられます)")
    int renderScale = 100;
};

RM_STRUCT(Label="ゲームの設定")
struct GameSettings {
    RM_PROPERTY(Edit, Label="ゲームの名前", Tooltip="書き出した exe の名前とウィンドウのタイトルに使います") std::string title = "My Game";
    RM_PROPERTY(Edit, Label="目標 FPS", Min=1, Max=240) int targetFps = 60;
    RM_PROPERTY(Edit, Label="物理の刻み (秒)", Min=0.001, Max=0.1, Step=0.001) float fixedTimestep = 0.02f;
    RM_PROPERTY(Edit, Label="背景の色", Min=0, Max=1) Color clearColor{0.10f, 0.10f, 0.12f, 1};
    RM_PROPERTY(Edit, Label="画面") DisplaySettings display;
    RM_PROPERTY(Edit, Label="タグ", Tooltip="エンティティに付ける名前の一覧 (スクリプトの rm::FindWithTag で探す)。エンティティのインスペクターの「タグ」に書きます") std::vector<std::string> tags;
    RM_PROPERTY(Edit, Label="レイヤー", Tooltip="エンティティの分け方の一覧。上から 1, 2, 3 … 番 (空のレイヤーは 0 番の既定)。スクリプトは rm::LayerIndex で番号を読みます。物理があると、下の「当たる組み合わせ」でレイヤーごとに当たる相手を選べます") std::vector<std::string> layers;
    // 参照 (id で保存する)。アイコンはゲームを書き出したときに使う。
    RM_PROPERTY(Edit, Label="アイコン", Tooltip="書き出したゲームのウィンドウとタスクバーの絵 (画像のアセット)", AssetKind="image") AssetRef icon;
    RM_PROPERTY(Edit, Label="最初のカメラ", Tooltip="ゲームビューと Play はこのエンティティのカメラから見ます (カメラの部品を付けたエンティティを選びます)") EntityRef startCamera;
    // ゲームの空間 (シーンビューの SceneViewInfo::space: "3d"、"2d" - ゲーム制作はそれを知らない)。
    // 2 つ以上あるときは、ゲームの設定 ▸ ゲーム設定 の「ゲームの空間」で選ぶ。空: 既定のもの。
    // インスペクターの欄にはしない (選択肢はプラグインから来る: その窓が自分で描く)。そのプラグインが
    // ないときも、書かれたまま保持する。
    RM_PROPERTY() std::string space;
    // どのスクリプトがどれより先に動くか (型ごと。同じ型は、つけた順)。
    RM_PROPERTY(Edit, Label="スクリプトの実行順", Tooltip="プレイヤーが動いてからカメラが追う、のように型の順番を決めます。小さいほど先") std::vector<ScriptOrderEntry> scriptOrder;
    RM_PROPERTY(Edit, Label="Play 中のビルド", Tooltip="Play 中にスクリプトのビルドが終わったとき。すぐ入れ替えると、欄の値は名前で引き継ぎ、BeginPlay は呼ばずに OnReloaded を呼びます (RM_TRANSIENT の欄は既定の値に戻ります)") ScriptReload scriptReload = ScriptReload::AtStop;
    // スクリプトが名前で読むもの (rm::Input::Down("Jump")): エディターの Play とゲームで同じ。
    RM_PROPERTY(Edit, Label="入力", Tooltip="スクリプトはキーではなくアクションの名前で入力を読みます (ゲームパッドもそのまま使えます)") std::vector<InputAction> input = DefaultInputActions();
    // 複数のプレイヤー (rm::Input::Axis("MoveX", player)): それぞれが自分のスロットのゲームパッドを
    // 持つ。キーボードとマウスはこのプレイヤーに行く (1 = 1P)。
    RM_PROPERTY(Edit, Label="キーボードとマウスのプレイヤー", Tooltip="何人かで遊ぶとき、キーボードとマウスを使う人 (1 = 1P)。ほかの人はゲームパッドだけ。プレイヤーを指定しない読み方 (rm::Input::Axis(\"MoveX\")) は今までどおり全部を読みます", Min=1, Max=4) int keyboardPlayer = 1;
    RM_PROPERTY(Edit, Label="決定ボタン", Tooltip="ゲーム UI の決定と戻る (名前が UI で始まるアクション) をパッドのどのボタンで読むか。Switch は右の A で決定するのが任天堂の決まりです") ConfirmButton confirmButton = ConfirmButton::Auto;
    RM_PROPERTY(Edit, Label="ボタンの表示", Tooltip="スクリプトの rm::Input::ControlLabel が返すボタンの名前の種類。自動: そのプレイヤーがつないだパッドのとおり (つないでいないときは Xbox)") PadStyle padStyle = PadStyle::Auto;
    // ゲーム全体の値: Play のたびに (そして止まったときに) ここに戻る。rm::Save がこれを書く。
    RM_PROPERTY(Edit, Label="グローバル変数", Tooltip="ゲーム全体の値 (シーンを切り替えても残る)。スクリプトからは Global::名前。rm::Save::Write で保存できます") std::vector<GlobalVariable> globals;
    RM_PROPERTY(Edit, Label="音量", Tooltip="全体・BGM・効果音の大きさ。Play 中に変えるとすぐ聞こえ方が変わります") AudioVolumes volume;
    // 音のバスと効果 (docs/AUDIO_MIXER.md。中身は音のプラグインが読む)。
    RM_PROPERTY(Edit, Label="ミキサー", Tooltip="バスの木と効果 (.rmmixer。アセットのパネルの右クリック →「作成」→「ミキサー」、またはミキサーのパネルで作ります)。空: 全体の下に BGM と効果音だけ", AssetKind=".rmmixer") AssetRef mixer;
    RM_PROPERTY(Edit, Label="立体音響", Tooltip="ヘッドホンで上下・前後からも聞こえる音 (HRTF)。音源の「立体音響」の付いた、距離で小さくする音に掛かります") SpatialSoundSettings spatialSound;
    // シーンの切り替えの演出の既定 (docs/SCENE_TRANSITION.md): スクリプトの LoadScene と UI のボタンが演出を指定しないとき。
    RM_PROPERTY(Edit, Label="シーンの切り替えの演出", Tooltip="演出を指定しないシーンの切り替え (スクリプトの rm::Game::LoadScene(名前)・UI のボタン) に使います。カットは演出なし") SceneTransition transition = CutTransition();
    // シーンを裏で読む・重ねて読む・残す (docs/SCENE_LOADING.md)。どちらもゲームのシーンの一覧にあるシーン。空: なし。
    RM_PROPERTY(Edit, Label="いつも読むシーン", Tooltip="ゲームの始め (Play・書き出したゲーム) に最初のシーンに重ねて読み、その物は全部シーンを切り替えても残ります。BGM や管理役を置くシーンに。空: なし", AssetKind=".rmscene")
    AssetRef alwaysScene;
    RM_PROPERTY(Edit, Label="読み込み中のシーン", Tooltip="切り替えの幕が閉じても次のシーンを読み終わっていないとき、その間だけ見せるシーン (スクリプトの rm::Game::LoadProgress で進み具合のバーを出せます)。空: 幕を閉じたまま待ちます", AssetKind=".rmscene")
    AssetRef loadingScene;
    // ゲームの中の言語と文字の表 (docs/LANGUAGE_DIALOG.md)。
    RM_PROPERTY(Edit, Label="言語", Tooltip="ゲームの中の文字を言語ごとに出す (文字 (UI) の「文字の表のキー」・スクリプトの rm::Lang・会話)") LanguageSettings language;
    RM_PROPERTY(Edit, Label="デバッグコンソール", Tooltip="Play 中に開けるコマンドとログの欄 (プラグイン「デバッグコンソール」)。書き出したゲームには、書き出しの「デバッグコンソールを入れる」をオンにしたときだけ入ります")
    DebugConsoleSettings debugConsole;
    RM_PROPERTY(Edit, Label="フォトモード", Tooltip="時間を止め、自由なカメラで写真を撮る (撮った絵は書き出したゲームではピクチャのフォルダ、Play ではプロジェクトの Library/Screenshots)")
    PhotoModeSettings photoMode;
    RM_PROPERTY(Edit, Label="画質", Tooltip="3D のモデルの自動の LOD の細かさと、遊ぶ人に画質を選ばせるか") GraphicsSettings graphics;
    RM_PROPERTY(Edit, Label="アクセシビリティ", Tooltip="遊ぶ人が変えられる設定 (画面の揺れ・動き・音量 …) の既定の値と、遊ぶ人に見せる項目 (プラグイン「アクセシビリティ」。遊ぶ人が変えた値はセーブの所の options.json)")
    AccessibilitySettings accessibility;
    // プラグインが足す欄 (GameSettingParts.h: ドット絵の「ドットの画面」…)。ファイルの "parts" に書く: 保存と読み込みは
    // 下の SaveGameSettings / LoadGameSettings を通す (reflect::Save / Load はこれを書かない・読まない)。
    RM_TRANSIENT() GameSettingParts parts;
    // 実績の一覧 (.rmachievements: プラグイン「実績」が読む。docs/ACHIEVEMENTS.md)。パネル「実績」が初めて行を足すときに作って入れる。
    RM_PROPERTY(Edit, Label="実績の一覧", Tooltip="ゲームの実績の一覧のファイル (パネル「実績」で作って書きます)。空: 実績なし", AssetKind=".rmachievements") AssetRef achievements;
};

// ゲームの設定の「レイヤー」`names` の中の `layer` の番号: 上から 1, 2, 3 …。空: 0 (既定)。一覧に無い名前: -1
// (rm::LayerIndex と、物理の当たる組み合わせ)。
int LayerNumber(const std::vector<std::string>& names, std::string_view layer);

// ゲームの設定の JSON (プラグインの欄 "parts" も)。`unknowns`: 知らないキー (reflect::Save / Load と同じ)。
// 読む前に settings.parts.SetTypes で出ている型を渡しておく (渡していない型は読んだまま持つ)。
json::Value SaveGameSettings(const GameSettings& settings, const reflect::Unknowns* unknowns);
void LoadGameSettings(GameSettings& settings, const json::Value& v, reflect::Unknowns* unknowns = nullptr, reflect::Warnings* warnings = nullptr);

}  // namespace rm::game_production
