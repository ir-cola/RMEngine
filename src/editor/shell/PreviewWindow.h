#pragma once
// アセットのプレビューを出す別の窓 (PreviewView の「別の窓に出す」)。パネルの窓 (FloatWindow) と違い、ドッキングの
// 仕組みを知らない: 動かしてもエディターには付かない。閉じる (×・Alt+F4・Esc) と、プレビューは元の場所に戻る。

#include "editor/app/ScreenWindow.h"
#include "editor/assets/PreviewView.h"

namespace rm::editor {

class EditorScreen;

class PreviewWindow final : public ScreenWindow {
public:
    PreviewWindow(App& app, EditorScreen& editor) : ScreenWindow(app), editor_(editor) {}
    bool Open(const PreviewView::WindowRect& rect, HWND owner);
    // 今の位置と大きさ (最小化していれば、前のもの)。
    PreviewView::WindowRect Rect();
    void OnLookChanged() override;

protected:
    void OnFrame(ui::Context& c, float width, float height) override;
    void OnCloseRequested() override;

private:
    EditorScreen& editor_;
    PreviewView::WindowRect rect_;
};

}  // namespace rm::editor
