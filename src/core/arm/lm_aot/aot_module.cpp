// Copyright 2026 Samus Returns port
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

// Compiled with the generated code: the registry as one Module. A library built from the
// player's dump (LM_AOT_SHARED, tools/lm/recomp/build_module.py) exports it; a recompiled
// build links it in. LM_AOT_RUNTIME_SHA256 is the hash of aot_runtime.h (see aot_generated.h).

#include "aot_generated.h"

#ifndef LM_AOT_RUNTIME_SHA256
#error "LM_AOT_RUNTIME_SHA256 must be defined (the SHA-256 of aot_runtime.h)"
#endif

#if defined(LM_AOT_SHARED) && defined(_WIN32)
#define LM_AOT_EXPORT __declspec(dllexport)
#elif defined(LM_AOT_SHARED)
#define LM_AOT_EXPORT __attribute__((visibility("default")))
#else
#define LM_AOT_EXPORT
#endif

extern "C" LM_AOT_EXPORT const LmAot::Module* lm_aot_module() {
    // Filled on each call rather than initialized once: no guard variable, so the library
    // needs nothing from the C++ runtime.
    static LmAot::Module module;
    module = LmAot::Module{
        LmAot::kModuleVersion,
        static_cast<LmAot::u32>(sizeof(LmAot::Ctx)),
        LM_AOT_RUNTIME_SHA256,
        LmAot::kShards,
        LmAot::kShardCount,
        LmAot::kCodeSha256,
        LmAot::kTextBase,
        LmAot::kTextSize,
        LmAot::kPatchable,
        LmAot::kPatchableCount,
    };
    return &module;
}

#ifdef LM_AOT_SHARED
// Not part of Module, so libraries built before it still load: polterscreen looks this up when a game mod changes
// the code, and asks for a rebuild without it. (A recompiled build links code generated earlier, without spans.)
extern "C" LM_AOT_EXPORT const LmAot::RegionSpan* lm_aot_region_spans(LmAot::u32* count) {
    *count = LmAot::kRegionSpanCount;
    return LmAot::kRegionSpans;
}
#endif
