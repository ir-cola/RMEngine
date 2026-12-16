#pragma once
// ペンとマウスの入力を 1 本の点の並びにする (docs/PAINT.md 6 章)。
//
// Windows はペンの動きを 2 通りで送ってくる: ペンの点 (WM_POINTER。筆圧つき) と、同じ動きのマウスのメッセージ
// (Windows が作るもの・タブレットのドライバーが作るもの)。両方を点にすると、少しずれた 2 本の線になり、
// 筆圧の無い点 (マウス: 1) が混ざって太さが変わらない。Windows が作るマウスのボタンは長押しの判定で
// 遅れたり、右クリックに変わったりして、線が途中で切れる。
//
// ここで決める: ペンが近くにある間 (と離れてから少し) は、マウスの動きと左ボタンを使わない。ボタンも位置も
// ペンの点から作る。筆圧はオプション「ペンの読み方」どおり (Windows Ink / WinTab / 自動)。
// Windows を呼ばない (時刻は呼ぶ側が渡す): テストで確かめる。

#include "ui/Types.h"

#include <cstdint>
#include <optional>

namespace rm::ui {

enum class PenApiChoice : uint8_t { Auto, WindowsInk, WinTab };
enum class PressureFrom : uint8_t { None, WindowsInk, WinTab };  // 最後に使った筆圧の出どころ (ログ用)

// ペン (WM_POINTER) の 1 点。
struct PenPoint {
    float x = 0, y = 0;                // DIP
    bool contact = false;              // 触れている
    std::optional<float> inkPressure;  // Windows Ink の筆圧 0..1 (送らないペンもある)
    bool eraser = false;               // 後ろの消しゴムの側
    bool barrel = false;               // 横のボタンを押している (触れたとき: 右ボタン)
};

class PenRouter {
public:
    static constexpr uint64_t kQuietMs = 300;    // ペンが離れてから、マウスを使い始めるまで
    static constexpr uint64_t kForgetMs = 2000;  // 浮かせたペンの知らせがこれだけ無ければ、離れたことにする

    void SetApi(PenApiChoice a) { api_ = a; }
    PenApiChoice Api() const { return api_; }

    struct ButtonChange {
        int button = -1;  // -1: 変わっていない
        bool down = false;
    };
    // ペンの点 (古い順に 1 つずつ)。in の位置・ボタン・点を変える。wintab: その時の WinTab の筆圧 (あれば)。
    ButtonChange Pen(Input& in, uint64_t ms, const PenPoint& p, std::optional<float> wintab);
    // ペンが遠くへ離れた (WM_POINTERLEAVE) / 取られた (WM_POINTERCAPTURECHANGED)。押していたら離す。
    ButtonChange PenGone(Input& in, uint64_t ms);
    // ペンが近い間 (触れている・浮かせている・離れてから kQuietMs): マウスの動きと左ボタンは使わない。
    bool PenNear(uint64_t ms) const;
    bool PenDown() const { return penButton_ >= 0; }
    // マウスの点 (動き・左ボタンを押した所)。ペンが近い間は何もしない。
    void MouseSample(Input& in, uint64_t ms, std::optional<float> wintab) const;
    PressureFrom LastPressureFrom() const { return from_; }

private:
    float Pressure(const PenPoint& p, std::optional<float> wintab);

    PenApiChoice api_ = PenApiChoice::Auto;
    bool near_ = false;
    uint64_t lastPenMs_ = 0;
    bool seen_ = false;    // ペンの点が 1 つでも来た
    int penButton_ = -1;   // ペンで押しているボタン
    PressureFrom from_ = PressureFrom::None;
};

}  // namespace rm::ui
