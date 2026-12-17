#include "AccessibilitySample.h"

void AccessibilitySample::BeginPlay(rm::Entity self) {
    (void)self;
    if (!rm::Subtitle::Show(line, seconds, speaker)) rm::Log::Info("アクセシビリティの見本: 字幕はオフです");
    if (flash > 0) rm::Screen::Flash(rm::Color{1, 1, 1, 1}, flash, 0.5f);
}
