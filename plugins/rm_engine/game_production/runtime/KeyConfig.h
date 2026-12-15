#pragma once
// キー設定の画面 (遊ぶ人が割り当てを変える) のための純粋な計算 (rm::Input::RowControl ... の中身)。
//
// 画面の 1 行 = アクションと向き (MoveX の「左へ」は向き -1、「右へ」は +1。ジャンプのようなボタンのアクションは +1)。
// 列は機器: キー (キーボードとマウスのボタン) とパッド。その行・列の割り当ては、その機器のもので、向きが合う
// 最初のもの。スティックの軸まるごと (PadLeftStickX ...) は列に出さない (両方の向きに効き、変えずにいつも効く)。
// ほかの行と同じボタンを使っていてもそのまま入れる (遊ぶ人に知らせる: PlacesUsing が 2 つ以上)。

#include "rm_engine/game_production/runtime/GameSettings.h"

#include <span>
#include <string>
#include <vector>

namespace rm::game_production {

struct InputFrame;

// 列: 0 キー (キーボードとマウスのボタン)、1 パッド。
enum class BindDevice : int { Keys = 0, Pad = 1 };

// そのコントロールの機器。false: どちらでもない (None、知らない値)。
bool DeviceOf(InputControl c, BindDevice* out);
// スティックの軸まるごと (PadLeftStickX / Y、PadRightStickX / Y: -1..1)。
bool IsStickAxis(InputControl c);
// 押されたもの (AnyPressed: スティックは軸と向き -1 / 1) を、ボタンのように読めるものに: スティックの軸は
// その向き (PadLeftStickX と -1 -> PadLeftStickLeft)。ほかはそのまま。
InputControl AsButton(InputControl c, float direction);

// 行 (向き: 0 以上 = +、負 = -) と列の割り当ての番号。-1: 無い。
int RowBindingIndex(const InputAction& a, float direction, BindDevice device);
// その行と列に `control` (AsButton したもの) を入れる: 前のものを置き換える (無ければ足す)。向きは行のもの。
// false: `control` がその列の機器のものでない。
bool SetRowBinding(InputAction& a, float direction, BindDevice device, InputControl control);

// そのボタン (AsButton したもの) を使っている所 (アクションと向き)。UI のアクション (UIUp ...) は数えない
// (ゲームの操作と同じキーを使うのが決まり)。スティックの軸まるごとは、その 2 つの向きとして数える。
// 同じアクションの同じ向きは 1 つ。
struct BindingPlace {
    std::string action;
    float direction = 1;  // 1 / -1
    bool operator==(const BindingPlace&) const = default;
};
std::vector<BindingPlace> PlacesUsing(std::span<const InputAction> actions, InputControl button);

// 何も押されていないことにする (キー・マウスのボタン・パッド・ホイール)。パッドがつながっているか・その種類・
// 決定ボタンはそのまま (ボタンの名前を見せるため)。キー設定が押されるのを待つ間、ゲームと UI に渡すもの。
void ReleaseEverything(InputFrame& f);

}  // namespace rm::game_production
