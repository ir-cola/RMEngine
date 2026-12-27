#pragma once
// アクション名での入力 (設計 TestEngine NewEngineBluePrint 5: スクリプトはキーコードを持たない -
// だからゲームパッドもすべてのスクリプトに届く)。ランタイム側: エディターの Play と書き出した
// ゲームは、このコードで同じように入力を読む。
//
//   InputReader::Read()   1 フレームに 1 回 (ScriptRunner::Frame): キーとマウスのボタン
//                         (GetAsyncKeyState) とゲームパッド (Xbox のものは XInput、PlayStation・Switch・
//                         ほかのものは Windows.Gaming.Input: どちらも Windows にある) - このプログラムの
//                         ウィンドウが前にあるときだけ (他のアプリに打ったキーでゲームが動くことはない)
//   InputFrame            読んだもの (ただのデータ: テストは自分で作る)
//   EvaluateAction        ゲーム設定の 入力 のアクションを 1 フレームで評価する: その軸と、押されているか
//
// Pressed / Released は、このフレームと前のフレームを比べる (ScriptWorld が両方を持つ)。
//
// どの種類のパッドも同じ場所に読む (PadA = 4 つのボタンの下 ...)。生のパッド (RawGameController) の
// ボタンと軸は、その種類の表 (PadMappingFor: メーカーと製品の番号で) を通してそこへ入る。種類ごとに
// ボタンに書いてある名前: ControlLabel。パッドの番号 (パッド 1..4) は、つないだ順で、抜くまで変わらない
// (AssignSlots。Xbox のパッドは XInput の番号を優先する)。

#include "base/Json.h"
#include "rm_engine/game_production/runtime/GameSettings.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

inline constexpr int kPadControlBase = 0x100;  // InputControl::PadA
inline constexpr size_t kPadControls = 28;     // PadA .. PadRightStickRight
inline constexpr size_t kPadButtons = 14;      // PadA .. PadRight (ボタンと十字キー: 0 か 1)

inline constexpr int kPlayers = 4;  // パッド 1..4 = プレイヤー 0..3 (スクリプトが並べ替えてよい: ArrangePlayers)

// パッドの種類 (ボタンに書いてある名前と、決定ボタンの場所が違う)。
enum class PadKind : uint8_t { None = 0, Xbox, PlayStation, Switch, Other };
// 種類の名前 ("Xbox"、"PlayStation"、"Switch"、"Controller"。None: "")。パッドが名前を言わないときの名前。
const char* PadKindName(PadKind k);

struct InputFrame {
    std::array<uint8_t, 256> keys{};        // 仮想キーコードごと (マウスのボタンも): 1 = 押されている
    std::array<float, kPadControls> pad{};  // InputControl ごと - PadA: ボタンは 0 / 1、トリガーは 0..1、スティックは -1..1
                                            // (全パッド: 各コントロールは、一番強く押しているパッドのもの)
    std::array<std::array<float, kPadControls>, kPlayers> pads{};  // ... 各パッドを別々に (スロットごと)
    std::array<uint8_t, kPlayers> padConnected{};                   // 1: そのスロットにパッドがある
    std::array<PadKind, kPlayers> padKind{};                        // その種類
    float wheel = 0;  // 前のフレームからのマウスホイールのノッチ数 (+: 奥へ)
    // UI のアクション (名前が UI で始まる) を読むときの決定ボタン (ホストがゲームの設定から入れる)。
    ConfirmButton confirm = ConfirmButton::Auto;

    bool operator==(const InputFrame&) const = default;  // (リプレイ: 前のフレームから変わった所だけを書く)
};

// フレームでの 1 つのコントロールの値: キーやボタンは 0 / 1、トリガーは 0..1、スティックは -1..1
// (None と、このバージョンが知らない値は 0)。
float ControlValue(const InputFrame& f, InputControl c);

struct ActionValue {
    float axis = 0;     // すべての割り当ての値 x scale を足して、-1..1 に切ったもの
    bool down = false;  // 割り当てのどれかが 0.5 以上 (どちら向きでも: scale 1 でスティックを左に倒したときも)
};
// 名前が UI で始まるアクションは、右で決定するパッド (SwapsConfirm) の下と右のボタンを入れ替えて読む。
ActionValue EvaluateAction(const InputAction& a, const InputFrame& f);
// 1 人のプレイヤー (0..3) 用の同じもの: パッドのコントロールはそのプレイヤーのパッドだけから、
// キーとマウスのボタンは、そのプレイヤーが `keyboardPlayer` のときだけ。player < 0: 全員 (上と同じ)。
float ControlValue(const InputFrame& f, InputControl c, int player, int keyboardPlayer);
ActionValue EvaluateAction(const InputAction& a, const InputFrame& f, int player, int keyboardPlayer);
// `before` から `now` の間に `player` (< 0: 誰でも) に押されたもの: キーかマウスのボタン、パッドの
// ボタンかトリガー、半分を超えて倒されたスティック (- 側に倒したときは *direction が -1)。
// 何もなければ None。キーが先 (小さいコードから)、その後にパッドのコントロールをその順で。
InputControl AnyPressed(const InputFrame& now, const InputFrame& before, int player, int keyboardPlayer, float* direction);
// ゲーム設定が保存するときのコントロールの名前 ("Space"、"PadA"。一覧に名前がないキー: "Key0x5B")。
std::string ControlName(int control);

// --- パッドの種類ごとの表示と決定ボタン ---------------------------------------------------------
// パッドのコントロールに、その種類のパッドで書いてある名前 (UTF-8: "A" / "×" / "B" ...)。キーとマウス: ""
// (それらの名前は ControlName)。None / Other: Xbox の名前。
std::string_view ControlLabel(InputControl c, PadKind kind);
// 名前を見せる種類: ゲームの設定の ボタンの表示 が決めていればそれ、自動ならつないだパッドの種類
// (Xbox / PlayStation / Switch)、それ以外 (つないでいない、ほかのパッド) は Xbox。
PadKind ShownKind(PadStyle style, PadKind connected);
// そのパッドは UI のアクションで下と右のボタンを入れ替えて読む (右で決定する)。
bool SwapsConfirm(ConfirmButton confirm, PadKind kind);
// UI のアクション (名前が UI で始まる)。
bool IsUiAction(std::string_view name);
// プレイヤー (-1: 誰でも - つないでいる最初のパッド) のパッドの種類。None: つないでいない。
PadKind PlayerPadKind(const InputFrame& f, int player);
// コントロールの、そのプレイヤーに見せる名前: パッドのものは ControlLabel (ShownKind の種類で)、キーと
// マウスのものは ControlName。
std::string PlayerControlLabel(InputControl c, const InputFrame& f, int player, PadStyle style);
// アクションのボタンの名前 ("×"、"Enter" ...: 「× で決定」のような案内に)。プレイヤーがパッドを
// つないでいればパッドの最初の割り当て (UI のアクションは、右で決定するパッドでは下と右を入れ替えた
// もの)、でなければ最初のキーかマウスの割り当て (無ければ、もう一方)。割り当てが無い: ""。
std::string ActionLabel(const InputAction& a, const InputFrame& f, int player, PadStyle style);
// スティックの向き (PadLeftStickUp ...) を軸から埋める (その場で)。
void FillStickWays(std::array<float, kPadControls>& pad);

// --- プレイヤーとパッド (rm::Input::SetPlayerPad) ------------------------------------------------
// padOf[player] = そのプレイヤーが使うパッドの番号 (0..3)。いつも 0..3 の並べ替え。
using PlayerPads = std::array<int, kPlayers>;
inline constexpr PlayerPads kPadsInOrder{0, 1, 2, 3};
// `player` に `pad` を付ける。それまで `pad` を使っていたプレイヤーは、`player` の前のパッドに替わる
// (入れ替え: 2 人が同じパッドを持つことはない)。範囲の外: 何もせず false。
bool SetPlayerPad(PlayerPads& padOf, int player, int pad);
// パッドの番号ごとのフレーム (InputReader::Read) を、プレイヤーごとに並べ替える (pads・padConnected・
// padKind)。全員分の pad (一番強く押しているもの) は変わらない。
void ArrangePlayers(InputFrame& f, const PlayerPads& padOf);

// --- キーボードをほかの物が使っている間 (ScriptWorld::keyboardTaken: デバッグコンソール) ----------------------
// マウスのボタン (左・右・中・戻る・進む) 以外のキーを全部離したことにする。パッドとホイールはそのまま。
void ReleaseKeyboard(InputFrame& f);
// マウスのボタン以外のキーがどれか押されているか。
bool AnyKeyboardKeyDown(const InputFrame& f);

// --- プレイヤーの割り当て (rm::Input::SetBinding ... SaveBindings): プレイヤーの PC の input.json ---
//   { "kind": "rm_engine.input_bindings", "format": 1, "actions": [ { "name": "Jump", "bindings": [...] } ] }
// ゲームにあるアクションだけを (名前で) 取り込む。ファイルにないアクションは、ゲームのものを保つ。
inline constexpr char kBindingsKind[] = "rm_engine.input_bindings";
json::Value BindingsToJson(std::span<const InputAction> actions);
std::vector<InputAction> BindingsFromJson(std::span<const InputAction> game, const json::Value& saved);
// その名前のアクション (最初のもの。名前は大文字小文字も含めそのまま比べる)。なければ null。
const InputAction* FindAction(std::span<const InputAction> actions, std::string_view name);
// ... または、ゲーム設定にその名前のものがないとき (標準になる前に作ったゲーム)、DefaultInputActions の
// 標準のもの。どちらにもなければ null。
const InputAction* ActionOrStandard(std::span<const InputAction> actions, std::string_view name);

// --- 押しっぱなし ↔ 切り替え (docs/ACCESSIBILITY.md 2-b) ---------------------------------------------
// 切り替えにしたアクションは、押すたびにオン / オフ (押していなくても、オンの間は rm::Input::Down が true)。
struct ToggleLatch {
    bool on = false;      // このフレーム: 押している扱い
    bool before = false;  // 前のフレームの on (Pressed / Released)
    bool held = false;    // 前のフレームで本当に押していた (押した瞬間だけ切り替える)
};
// このフレームの本当の押している `down` で進める。
void StepToggle(ToggleLatch& t, bool down);
// "Run, Crouch" → {"Run", "Crouch"} (前後の空白を除く・空と重なりは捨てる)。
std::vector<std::string> SplitNames(std::string_view list);
// 切り替えにするか: 作る人が「切り替えにできる」を付け、遊ぶ人が選んだ (`names` に名前がある)。
bool IsToggled(const InputAction& a, std::span<const std::string> names);

// ゲーム UI のアクション (どの新しいゲームの 入力 にもある。UI はこれだけを読み - パッドやキーを
// 自分では決して読まない)。Up / Down / Left / Right: 軸が 0.5 以上 (スティックをその向きに倒した)。
inline constexpr char kUiUp[] = "UIUp";
inline constexpr char kUiDown[] = "UIDown";
inline constexpr char kUiLeft[] = "UILeft";
inline constexpr char kUiRight[] = "UIRight";
inline constexpr char kUiSubmit[] = "UISubmit";  // 選んでいるボタンを押す
inline constexpr char kUiCancel[] = "UICancel";  // 戻る (最後に開いたウィンドウを閉じる)

// 1 フレームの間に離されたマウスのボタン (エディターの Play: 階層やインスペクターへのクリックは
// ゲームのものではない - ゲームビューの上のものだけ)。
void DropMouseButtons(InputFrame& f);

// 円形のデッドゾーンつきのスティック (XInput の軸ごとに -32768..32767): その内側は 0。外側は、
// デッドゾーンの縁が 0、いっぱいに倒したときが 1 になるよう長さを直す (向きは保つ)。
std::array<float, 2> StickValue(int x, int y, int deadZone);
// しきい値つきのトリガー (0..255): それより下は 0、その上は 0..1。
float TriggerValue(int v, int threshold);

// GetAsyncKeyState で「押されている」を読めない仮想キー: IME のキー (0xF0-0xF6: 英数・カタカナ・
// ひらがな・半角/全角 ...) は切り替えの状態を返すので、押していないのに押したままに見える。
constexpr bool KeyStateUnreadable(int vk) { return vk >= 0xF0 && vk <= 0xF6; }

// このプログラムのスレッドが受け取ったキー押下メッセージを、仮想キーごとに数えたもの (マウスの
// ボタンも)。2 つのフレームの間に押して離したキー (ちょんと叩く、勝手に打つコンピューター、遅い
// フレーム) は、フレームが見たときには押されていない: それでも、この数は増えている。
struct KeyPresses {
    std::array<uint32_t, 256> count{};
};
// `seen` より後に押されたキーは、このフレームで押されている (離されていれば次のフレームで上がる:
// Pressed と Released の両方が 1 回ずつ見る)。
void AddMissedPresses(InputFrame& f, const KeyPresses& now, const KeyPresses& seen);

// --- 生のパッド (Windows.Gaming.Input の RawGameController) を共通の場所へ ------------------------
// 読み方の表。番号は RawGameController のボタン・軸の番号 (HID の順)。-1: 無い。
struct PadMapping {
    PadKind kind = PadKind::Other;
    // PadA, PadB, PadX, PadY, PadLB, PadRB, PadBack, PadStart, PadLeftThumb, PadRightThumb
    std::array<int8_t, 10> buttons{};
    std::array<int8_t, 2> triggerAxes{};     // L2, R2 を軸 (0..1) で ...
    std::array<int8_t, 2> triggerButtons{};  // ... またはボタンで
    std::array<int8_t, 4> stickAxes{};       // 左 x、左 y、右 x、右 y (0..1、真ん中 0.5、y は下が 1)
};
// メーカー (vendor id) と製品の表: Sony (DualShock 4 / DualSense)、Nintendo (Switch の Pro コントローラー)。
// ほか: よくある HID の順の表 (種類 Other)。
const PadMapping& PadMappingFor(uint16_t vendor, uint16_t product);
// 1 回の生の読み取りを共通の場所へ。`hat`: 最初のスイッチ (GameControllerSwitchPosition: 0 真ん中、
// 1 上、2 右上 ... 8 左上)。
std::array<float, kPadControls> MapRawPad(const PadMapping& m, std::span<const uint8_t> buttons, int hat, std::span<const double> axes);

// どのパッドがどの番号 (パッド 1..4) に入るか。`before`: 前の番号ごとの id ("" 空き)。`present`: 今あるパッド
// (見つけた順) と、入りたい番号 (Xbox: XInput の番号。-1: どこでも)。前からあるものはその番号のまま、
// 新しいものは入りたい番号が空いていればそこ、でなければ最初の空き (5 つ目からは待つ)。
struct PadSeat {
    std::string id;
    int preferred = -1;
};
std::array<std::string, kPlayers> AssignSlots(const std::array<std::string, kPlayers>& before, std::span<const PadSeat> present);

// キーボード、マウスのボタン、ゲームパッドを読む (4 つすべて: 各コントロールは一番強く押している
// パッドのもの)。空だった XInput のスロットは、1 秒後にしかもう一度聞かない (XInput は空の
// スロットが遅い: 4 つを毎フレーム聞くと時間がかかる)。今押されているキー (GetAsyncKeyState) と、
// 前のフレームから押されたもの (KeyPresses。読むスレッド - エディターの UI スレッド、書き出した
// ゲームでは唯一のスレッド - の WH_GETMESSAGE フックから)。
// --- Alt+Enter (全画面とウィンドウの切り替え: game/Player.cpp が窓の知らせで受ける) -------------------------
// その Enter はゲームのもの (「決定」) ではないので、離すまで押していないことにする (先に Alt を離しても)。Enter を先に
// 押していたときは、そのまま渡す (切り替えも起きない)。
struct AltEnter {
    bool down = false;    // 前のフレームで Enter を押していた
    bool hidden = false;  // 今の Enter は切り替えの物
};
// `message`: 前のフレームからの間に、窓が Alt+Enter の知らせを受けた。
void HideAltEnter(AltEnter& state, InputFrame& f, bool message);

class InputReader {
public:
    ~InputReader();
    InputFrame Read();
    // パッド `slot` (0..3) を `seconds` 秒振動させる (low: 左の重いモーター、high: 右の軽いモーター、
    // 0..1) - 終わると Read が止める。Xbox のパッドだけ (PlayStation・Switch は震えない)。
    // StopVibration: まだ動いているすべてのパッドを止める。
    void Vibrate(int slot, float low, float high, double seconds);
    void StopVibration();
    // ここまでに数えた押下はゲームのものではない (2 回の Play の間のエディターでの入力): 次の Read は、
    // これより後のものだけを見る。
    void Forget();

private:
    AltEnter altEnter_;
    std::array<uint64_t, 4> shakeUntil_{};  // XInput の番号ごと: 振動が止まる時刻の GetTickCount64 (0: 振動していない)
    KeyPresses seen_;                     // 最後の Read のときの数
};

// 今のすべてのパッド (パッドの番号ごと)。デバッグパネル用 (ゲームの読み取りではない: ゲームの入力は
// 何も取らない。番号は InputReader と同じ: 同じ表を使う)。
struct PadState {
    bool connected = false;
    PadKind kind = PadKind::None;
    std::string name;                          // "Xbox Controller"、"DualSense Wireless Controller" ...
    std::array<float, kPadControls> values{};  // InputControl ごと - PadA (InputFrame::pad と同じ)
    int battery = -1;                          // 0 空 .. 3 満タン、-1: 有線、または不明
};
class PadWatcher {
public:
    std::array<PadState, kPlayers> Read();
    // Windows.Gaming.Input が使えない (PlayStation・Switch のパッドは読めない)。
    static bool RawPadsUnavailable();
};

// --- Windows.Gaming.Input (PadsWgi.cpp) --------------------------------------------------------------
struct RawPad {
    std::string id, name;
    uint16_t vendor = 0, product = 0;
    std::vector<uint8_t> buttons;  // 1 = 押している
    int hat = 0;
    std::vector<double> axes;
    int battery = -1;  // 0..3、-1: 有線、または不明 (`withBattery` のときだけ読む)
};
// Xbox のパッドでない生のパッド (Xbox のものは XInput が読む) を今の状態で。false: Windows.Gaming.Input が
// ここでは使えない (1 回だけ試す)。
bool ReadRawPads(std::vector<RawPad>& out, bool withBattery);

}  // namespace rm::game_production
