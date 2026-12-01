// turnip_choice.h - which Vulkan driver the game process uses (lead 2026-11-24: Turnip's default-on path, debug test copy first).
//
// Fork (okkyun7-cmd, 2026-11-30): the player picks the driver (Settings > Performance > Graphics driver, settings/gpu-driver.txt):
//   (no file) / "auto"  Turnip on the GPUs this build lists (RECOMP_TURNIP_AUTO_*), the system driver elsewhere;
//   "system"            the system (Qualcomm) driver;
//   "bundled"           the Turnip driver packaged in the app (nativeLibraryDir/libvulkan_freedreno.so);
//   "custom"            the player's own Turnip driver, imported as an AdrenoTools .zip (files/turnip/custom/).
// The developer switches still win:
//   files/private-trace/diag-turnip-off  forces the system driver (wins over everything);
//   files/private-trace/diag-turnip      forces Turnip on any GPU (testing; the switch the Turnip test copies used).
// A start that chose Turnip and never got past its first seconds (files/turnip/start-pending.txt left behind) falls back to the
// system driver for that same source until the player saves the setting again or imports another driver (files/turnip/failed.txt).
//
// Automatic list (CMake RECOMP_TURNIP_AUTO, gradle -PturnipAuto): a722 = the Retroid Pocket Duo (Dragonwing Q7790, Adreno 722),
// a730 = Snapdragon 8 Gen 1 / 8+ Gen 1. The fork's default is a722 only: its bundled driver is turnip-adreno722-duo.
// Pure: no I/O. The loader (private_trace_jni.cpp) reads the files and the system properties and logs the answer.
#pragma once
#include <cstdint>
#include <cstring>

#ifndef RECOMP_TURNIP_AUTO_A722
#define RECOMP_TURNIP_AUTO_A722 1
#endif
#ifndef RECOMP_TURNIP_AUTO_A730
#define RECOMP_TURNIP_AUTO_A730 0
#endif

namespace turnip_choice {

enum class Pref { Auto, System, Bundled, Custom };
enum class Source { None, Bundled, Custom };

struct Choice {
    bool turnip;
    Source source;        // which file is opened when turnip is true
    const char* reason;   // off-switch | on-switch | failed-last-start | setting-system | setting-bundled | setting-custom |
                          // bundled-missing | custom-missing | auto-a722 | auto-a730 | other-gpu
};

// The Qualcomm driver's VkPhysicalDeviceProperties::deviceID on the Duo is the GPU chip id (turnip-adreno722-duo README).
constexpr std::uint32_t Adreno722ChipId = 0x43020100u;

inline const char* word(Source s) { return s == Source::Bundled ? "bundled" : s == Source::Custom ? "custom" : "none"; }

// settings/gpu-driver.txt: its first word; anything else (or no file) is Auto.
inline Pref parsePref(const char* text) {
    if (!text) return Pref::Auto;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    auto is = [&](const char* w) {
        const std::size_t n = std::strlen(w);
        return std::strncmp(text, w, n) == 0 && (text[n] == 0 || text[n] == '\n' || text[n] == '\r' || text[n] == ' ' || text[n] == '\t');
    };
    if (is("system")) return Pref::System;
    if (is("bundled")) return Pref::Bundled;
    if (is("custom")) return Pref::Custom;
    return Pref::Auto;
}

// files/turnip/failed.txt holds the source word of the start that failed.
inline Source parseSource(const char* text) {
    if (!text) return Source::None;
    if (std::strncmp(text, "bundled", 7) == 0) return Source::Bundled;
    if (std::strncmp(text, "custom", 6) == 0) return Source::Custom;
    return Source::None;
}

inline bool socIs(const char* soc, const char* known) {
    const std::size_t n = std::strlen(known);
    return soc && std::strncmp(soc, known, n) == 0 && !(soc[n] >= '0' && soc[n] <= '9');
}

// "SM8450", "SM8475" (also with a letter suffix, e.g. "SM8475P"); not "SM84750".
inline bool adreno730Soc(const char* soc) {
    return socIs(soc, "SM8450") || socIs(soc, "SM8475");
}

// soc: ro.soc.model (Android 12+); platform: ro.board.platform, the fallback when soc is empty.
inline bool adreno730(const char* soc, const char* platform) {
    if (soc && *soc) return adreno730Soc(soc);
    return platform && std::strcmp(platform, "taro") == 0;
}

// The Duo. Strongest signal first: the system driver's device id or name (GpuCheck's probe line, files/turnip/gpu-probe.txt), then
// the kernel's GPU model (/sys/class/kgsl/kgsl-3d0/gpu_model, e.g. "Adreno722v1"), then the SoC model. ro.board.platform is NOT
// used: the Duo's platform name ("sun") is shared with other Snapdragon chips.
inline bool adreno722(std::uint32_t deviceId, const char* gpuName, const char* kgslModel, const char* soc) {
    if (deviceId == Adreno722ChipId) return true;
    if (gpuName && std::strstr(gpuName, "Adreno (TM) 722")) return true;
    if (kgslModel && (std::strncmp(kgslModel, "Adreno722", 9) == 0)) return true;
    return socIs(soc, "CQ7790") || socIs(soc, "CQ7790S") || socIs(soc, "QCS7790") || socIs(soc, "QCM7790");
}

struct Inputs {
    bool offSwitch = false, onSwitch = false;
    Pref pref = Pref::Auto;
    bool bundledPresent = false, customPresent = false;
    Source failedLast = Source::None;   // the source of a start that never got past its first seconds
    bool a722 = false, a730 = false;    // the GPU, as adreno722() / adreno730() answered
};

inline Choice decide(const Inputs& in) {
    if (in.offSwitch) return {false, Source::None, "off-switch"};
    // the file this start would open
    Source want = Source::None;
    const char* reason = "other-gpu";
    if (in.onSwitch) {
        want = (in.pref == Pref::Custom && in.customPresent) ? Source::Custom
             : in.bundledPresent ? Source::Bundled : in.customPresent ? Source::Custom : Source::None;
        reason = "on-switch";
        if (want == Source::None) return {false, Source::None, "bundled-missing"};
    } else {
        switch (in.pref) {
            case Pref::System: return {false, Source::None, "setting-system"};
            case Pref::Bundled:
                if (!in.bundledPresent) return {false, Source::None, "bundled-missing"};
                want = Source::Bundled; reason = "setting-bundled"; break;
            case Pref::Custom:
                if (!in.customPresent) return {false, Source::None, "custom-missing"};
                want = Source::Custom; reason = "setting-custom"; break;
            case Pref::Auto:
                if (RECOMP_TURNIP_AUTO_A722 && in.a722) reason = "auto-a722";
                else if (RECOMP_TURNIP_AUTO_A730 && in.a730) reason = "auto-a730";
                else return {false, Source::None, "other-gpu"};
                want = in.customPresent ? Source::Custom : in.bundledPresent ? Source::Bundled : Source::None;
                if (want == Source::None) return {false, Source::None, "bundled-missing"};
                break;
        }
    }
    if (in.failedLast != Source::None && in.failedLast == want) return {false, Source::None, "failed-last-start"};
    return {true, want, reason};
}

}  // namespace turnip_choice
