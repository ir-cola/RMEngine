#include "KeyConfigScreen.h"

#include "KeyBindButton.h"
#include "RMUI.h"

#include <cstdio>

namespace {

constexpr float kMessageSeconds = 4;  // 知らせを出しておく秒

// 画面の「キー設定のボタン」(子をたどって全部、階層の順)。
void Collect(rm::Entity e, std::vector<rm::Entity>& out) {
    for (const rm::Entity& c : e.Children()) {
        if (c.Get<KeyBindButton>()) out.push_back(c);
        Collect(c, out);
    }
}
std::vector<rm::Entity> Buttons(rm::Entity screen) {
    std::vector<rm::Entity> out;
    Collect(screen, out);
    return out;
}

// 行の名前 (ボタンの親の「名前」の文字)。無ければアクションの名前。
std::string RowName(rm::Entity button) {
    const std::string name = rm::UI::Text(button.Parent().FindChild("名前"));
    if (!name.empty()) return name;
    const KeyBindButton* b = button.Get<KeyBindButton>();
    return b ? b->action : std::string();
}

// その所 (アクションと向き) の行の名前。画面に無い行はアクションの名前。
std::string PlaceName(rm::Entity screen, const rm::Input::Place& p) {
    for (const rm::Entity& e : Buttons(screen)) {
        const KeyBindButton* b = e.Get<KeyBindButton>();
        if (b && b->action == p.action && DirectionOf(*b) == p.direction) return RowName(e);
    }
    return p.action;
}

// ボタンに出す名前 (パッドはつないだパッドの種類の名前: A / × / B …)。
std::string Label(int control) { return control != 0 ? rm::Input::ControlLabel(control) : "なし"; }

// 待つのをやめるもの: Esc、パッドの列は START も。
bool IsCancel(int control, rm::Input::Device device) {
    return control == rm::Key::Escape || (device == rm::Input::Device::Pad && control == rm::Pad::Start);
}

// 書き出しの確かめ (自動で試す): ジャンプのキーを J に変え、攻撃も J にしてぶつかりを数え、パッドのボタンはキーの列に
// 入らないことを見て、既定に戻す (保存はしない)。
void SelfTest(rm::Entity screen) {
    using rm::Input::Device;
    const int before = rm::Input::RowControl("Jump", 1, Device::Keys);
    const bool jump = rm::Input::SetRowControl("Jump", 1, Device::Keys, rm::Key::J);
    const bool fire = rm::Input::SetRowControl("Fire", 1, Device::Keys, rm::Key::J);
    const int places = rm::Input::PlacesUsing(rm::Key::J);
    const bool wrongColumn = rm::Input::SetRowControl("Jump", 1, Device::Keys, rm::Pad::A);
    rm::Input::ResetBindings();
    const int after = rm::Input::RowControl("Jump", 1, Device::Keys);
    char buf[256];
    std::snprintf(buf, sizeof(buf), "キー設定の見本: ボタン %d 個。ジャンプのキー %s → J、J を使う所 %d か所、既定に戻して %s",
                  static_cast<int>(Buttons(screen).size()), Label(before).c_str(), places, Label(after).c_str());
    rm::Log::Info(buf);
    const bool ok = before == rm::Key::Space && jump && fire && places == 2 && !wrongColumn && after == rm::Key::Space;
    rm::Log::Info(ok ? "キー設定の見本: 試しました (OK)" : "キー設定の見本: 試したら違いました");
}

}  // namespace

void KeyConfigScreen::BeginPlay(rm::Entity self) {
    waiting = 0;
    changed = false;
    message.clear();
    if (selfTest) SelfTest(self);
}

void KeyConfigScreen::Tick(rm::Entity self, float dt) {
    (void)dt;
    const float real = rm::UnscaledDeltaTime();  // (ポーズで時間の倍率が 0 でも数える)
    messageTime += real;

    // 押されるのを待っている: 次に押されたもの (その列の機器のもの) をその行と列に入れる。
    if (waiting != 0) {
        const rm::Entity button(waiting);
        const KeyBindButton* b = button.Valid() ? button.Get<KeyBindButton>() : nullptr;
        waited += real;
        float pressed = 1;
        const int c = rm::Input::AnyPressed(-1, &pressed);
        if (!b) {
            waiting = 0;
        } else if (IsCancel(c, DeviceOf(*b)) || waited >= timeout) {
            waiting = 0;
            message = "「" + RowName(button) + "」はそのままです";
            messageTime = 0;
        } else if (c != 0 && rm::Input::DeviceOf(c) == DeviceOf(*b)) {  // (ほかの機器のものは待ち続ける)
            waiting = 0;
            if (rm::Input::SetRowControl(b->action.c_str(), DirectionOf(*b), DeviceOf(*b), c, pressed)) {
                changed = true;
                const int now = rm::Input::RowControl(b->action.c_str(), DirectionOf(*b), DeviceOf(*b));
                message = "「" + RowName(button) + "」を " + Label(now) + " にしました";
                std::string others;
                for (const rm::Input::Place& p : rm::Input::PlacesOf(now)) {
                    if (p.action == b->action && p.direction == DirectionOf(*b)) continue;
                    others += (others.empty() ? "「" : "・「") + PlaceName(self, p) + "」";
                }
                if (!others.empty()) message += "。" + others + "でも使っています (赤い枠)";
            } else {
                message = "「" + RowName(button) + "」には入れられません";
            }
            messageTime = 0;
        }
        if (waiting != 0) rm::Input::HoldInput();  // (次のフレームも、ゲームと UI には渡さない)
    }

    // ボタンの文字と赤い枠 (同じキーを複数の所で使っている)。
    for (const rm::Entity& e : Buttons(self)) {
        const KeyBindButton* b = e.Get<KeyBindButton>();
        const int c = rm::Input::RowControl(b->action.c_str(), DirectionOf(*b), DeviceOf(*b));
        rm::UI::SetText(e.FindChild("文字"), e.id == waiting ? "押してください…" : Label(c));
        const rm::Entity frame = e.FindChild("赤枠");
        const bool clash = c != 0 && rm::Input::PlacesUsing(c) > 1;
        if (frame.Valid() && frame.Active() != clash) frame.SetActive(clash);
    }

    // 案内。
    std::string text;
    if (waiting != 0) {
        const rm::Entity button(waiting);
        const KeyBindButton* b = button.Get<KeyBindButton>();
        const bool pad = b && DeviceOf(*b) == rm::Input::Device::Pad;
        char left[64];
        std::snprintf(left, sizeof(left), "あと %d 秒", static_cast<int>(timeout - waited + 0.99f));
        text = "「" + RowName(button) + "」に使う" + (pad ? "パッドのボタン" : "キー") + "を押してください\n(" +
               (pad ? "Esc か START" : "Esc") + " でやめる・" + left + ")";
    } else if (!message.empty() && messageTime < kMessageSeconds) {
        text = message;
    } else {
        text = "選んで決定 (クリック・Enter・パッドの A) すると、次に押したものに変わります\n赤い枠: 同じキーを複数の所で使っています";
        if (changed) text += "。保存していない変更があります";
    }
    if (const rm::Entity h(hint); h.Valid() && rm::UI::Text(h) != text) rm::UI::SetText(h, text);
}

void KeyConfigScreen::Listen(rm::Entity button) {
    if (waiting != 0) return;
    waiting = button.id;
    waited = 0;
    message.clear();
    rm::Input::HoldInput();  // (次のフレームから、押したものはゲームにも UI にも届かない)
}

void KeyConfigScreen::Save() {
    if (rm::Input::SaveBindings()) {
        changed = false;
        message = "保存しました。次に起動しても、この割り当てです";
    } else {
        message = "保存できませんでした";
    }
    messageTime = 0;
}

void KeyConfigScreen::Defaults() {
    rm::Input::ResetBindings();
    changed = true;
    message = "既定に戻しました (「保存」で残ります)";
    messageTime = 0;
}

void KeyConfigScreen::Back() {
    if (changed) rm::Input::LoadBindings();  // (保存していない変更を捨てる: 保存したもの / 無ければゲームの設定のもの)
    rm::Game::LoadScene(back);
}
