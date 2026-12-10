// スクリプト DLL への呼び出し。どれも __try / __except (構造化例外処理) の中: アクセス違反、
// ゼロ除算、スクリプトから投げられた C++ の例外は、ここで受け止め、呼んだ側がそのスクリプト
// だけを止める。これらの関数には巻き戻しが要るものは無い (__try は、デストラクタを持つ C++
// オブジェクトと同じ関数に置けない - C2712) ので、ポインターを渡すだけにしている。

#include "rm_engine/game_production/runtime/Scripts.h"

#include "platform/Crash.h"
#include "platform/Win.h"

#include <malloc.h>  // _resetstkoflw

#include <algorithm>
#include <format>

namespace rm::game_production {

namespace {

// 最後に受け止めた例外 (ScriptFaultText がそれを言葉にする)。確保はしない: フィルターの中で埋める。
thread_local platform::CrashInfo g_fault;

int Note(EXCEPTION_POINTERS* p) {
    platform::CaptureCrash(p, g_fault);
    return EXCEPTION_EXECUTE_HANDLER;
}

// スタックオーバーフローを受け止めたあとは、スタックにガードページが無くなる: 次の 1 回で
// プログラムがすぐに終わってしまう。_resetstkoflw がそれを戻す - スタックが巻き戻された、
// __except ブロックの外で。
unsigned long Recovered(unsigned long code) {
    if (code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();
    return code;
}

unsigned long CallHook(const RmScriptDesc& script, int hook, void* self, RmEntityId entity, float dt, RmEntityId other, const RmEvent* event) {
    __try {
        switch (hook) {
            case RM_HOOK_EVENT:
                if (script.onEvent && event) script.onEvent(self, entity, event);
                break;
            case RM_HOOK_HIT:
                if (script.onHit) script.onHit(self, entity, other);
                break;
            case RM_HOOK_TRIGGER_ENTER:
                if (script.onTriggerEnter) script.onTriggerEnter(self, entity, other);
                break;
            case RM_HOOK_TRIGGER_EXIT:
                if (script.onTriggerExit) script.onTriggerExit(self, entity, other);
                break;
            case RM_HOOK_CLICK:
                if (script.onClick) script.onClick(self, entity);
                break;
            case RM_HOOK_COLLISION_EXIT:
                if (script.onCollisionExit) script.onCollisionExit(self, entity, other);
                break;
            case RM_HOOK_FIXED_UPDATE:
                if (script.onFixedUpdate) script.onFixedUpdate(self, entity, dt);
                break;
            case 0:
                if (script.beginPlay) script.beginPlay(self, entity);
                break;
            case 1:
                if (script.tick) script.tick(self, entity, dt);
                break;
            case 3:
                if (script.onReloaded) script.onReloaded(self, entity);
                break;
            default:
                if (script.endPlay) script.endPlay(self, entity);
                break;
        }
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallResume(int (*resume)(void*, RmWait*), void* frame, RmWait* next, int* alive) {
    __try {
        *alive = resume(frame, next);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        *alive = 0;
        return GetExceptionCode();
    }
}

unsigned long CallDestroy(void (*destroy)(void*), void* frame) {
    __try {
        destroy(frame);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallConstruct(void (*construct)(void*), void* p) {
    __try {
        construct(p);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallDestruct(void (*destruct)(void*), void* p) {
    __try {
        destruct(p);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallCopy(void (*copy)(void*, const void*), void* dst, const void* src) {
    __try {
        copy(dst, src);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallCommand(void (*run)(void*, uint32_t, const char* const*), void* user, uint32_t argc, const char* const* argv) {
    __try {
        run(user, argc, argv);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        return GetExceptionCode();
    }
}

unsigned long CallInit(RmModuleInitFn init, const RmApi* api, uint32_t abi, const RmModule** out) {
    __try {
        *out = init(api, abi);
        return 0;
    } __except (Note(GetExceptionInformation())) {
        *out = nullptr;
        return GetExceptionCode();
    }
}

// `path` に `part` (小文字、区切りは \) があるか。
bool Contains(const std::string& path, std::string_view part) {
    std::string lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](char c) { return c == '/' ? '\\' : static_cast<char>(::tolower(static_cast<unsigned char>(c))); });
    return lower.find(part) != std::string::npos;
}

}  // namespace

std::string ScriptFaultText(unsigned long code) {
    if (g_fault.code != code) return std::format("例外 0x{:08X}", code);
    std::string text = platform::DescribeCrash(g_fault);
    // 場所: スクリプトの DLL の中で、ユーザーのソースの行 (生成した登録・エンジンの SDK・C++ のヘッダーは飛ばす)。
    std::string where, fallback;
    int shown = 0;
    for (const platform::StackFrameText& f : platform::SymbolizeStack(g_fault.stack)) {
        if (!f.module.starts_with("Scripts")) continue;
        if (fallback.empty()) fallback = platform::FrameText(f);
        if (f.file.empty() || Contains(f.file, "rm_scripts.cpp") || Contains(f.file, "\\sdk\\") || Contains(f.file, "\\vc\\tools\\")) continue;
        where += (where.empty() ? "" : " ← ") + platform::FrameText(f);
        if (++shown >= 4) break;
    }
    if (where.empty()) where = fallback;
    if (!where.empty()) text += "。場所: " + where;
    return text;
}

unsigned long CallScriptHook(const RmScriptDesc& script, int hook, void* self, RmEntityId entity, float dt, RmEntityId other,
                             const RmEvent* event) {
    return Recovered(CallHook(script, hook, self, entity, dt, other, event));
}

unsigned long CallCoroutineResume(int (*resume)(void*, RmWait*), void* frame, RmWait* next, int* alive) {
    return Recovered(CallResume(resume, frame, next, alive));
}

unsigned long CallCoroutineDestroy(void (*destroy)(void*), void* frame) { return Recovered(CallDestroy(destroy, frame)); }

unsigned long CallScriptConstruct(void (*construct)(void*), void* p) { return Recovered(CallConstruct(construct, p)); }
unsigned long CallScriptDestruct(void (*destruct)(void*), void* p) { return Recovered(CallDestruct(destruct, p)); }
unsigned long CallScriptCopy(void (*copy)(void*, const void*), void* dst, const void* src) { return Recovered(CallCopy(copy, dst, src)); }

unsigned long CallScriptCommand(void (*run)(void*, uint32_t, const char* const*), void* user, uint32_t argc, const char* const* argv) {
    return Recovered(CallCommand(run, user, argc, argv));
}
unsigned long CallScriptRelease(void (*release)(void*), void* user) { return Recovered(CallDestroy(release, user)); }

unsigned long CallModuleInit(RmModuleInitFn init, const RmApi* api, uint32_t abi, const RmModule** out) {
    return Recovered(CallInit(init, api, abi, out));
}

}  // namespace rm::game_production
