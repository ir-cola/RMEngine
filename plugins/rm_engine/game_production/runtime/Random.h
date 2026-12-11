#pragma once
// rm::Random の流れ (スクリプトの乱数。2026-12-11)。エンジンが 1 本持つ (ScriptWorld::random): どのスクリプトの DLL も、
// テンプレートのスクリプトも同じ流れを引く。種は Play / ゲームの始めにホストが決め (NewRandomSeed)、リプレイはその種を
// 記録して同じ数を出す (Replay.h)。
//
// 式は SDK の RMMath.h の Random (エンジンの無いときの流れ) と同じ: 同じ種なら同じ数の並び (TestScriptMath が比べる)。
// 前は流れが DLL の中にあり、最初の種がメモリの番地から決まっていたので、同じ入力でも Play ごとに違う数が出た。

#include <cstdint>

namespace rm::game_production {

struct RandomStream {
    static constexpr uint64_t kGolden = 0x9E3779B97F4A7C15ull;
    uint64_t state = kGolden;

    // rm::Random::Seed と同じ: 同じ種なら同じ並び (0 も使える)。
    void Seed(uint64_t seed) { state = seed ? seed * kGolden : kGolden; }
    // xorshift64*。
    uint64_t Next() {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        return state * 2685821657736338717ull;
    }
};

// 新しい種 (時計とカウンターから。Play ごとに違う)。
uint64_t NewRandomSeed();

}  // namespace rm::game_production
