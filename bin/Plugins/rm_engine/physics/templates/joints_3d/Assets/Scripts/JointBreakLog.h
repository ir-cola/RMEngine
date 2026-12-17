// 見本のスクリプト: この物 (か相手) の関節が壊れる力を超えて外れたら、コンソールに出す (OnEvent で "OnJointBreak" を受け取る)。
// 見本では、橋の真ん中の板に付いている (その板の関節の「壊れる力」は 300 N。重い玉が乗ると外れる)。
// A sample script: when a joint of this object (or of the object it is joined to) breaks because it was pulled harder than
// its break force, print it to the console (receives "OnJointBreak" in OnEvent).
#pragma once

#include "RM.h"

RM_SCRIPT(Label="関節が壊れたら知らせる")
struct JointBreakLog {
    void OnEvent(rm::Entity self, const rm::Event& e);
};
