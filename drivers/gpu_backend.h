// Which driver draws: one choice, shared by the Vulkan front end, the allocator and the display.
// By itself: Adreno (/dev/kgsl-3d0) -> Turnip, Mali (/dev/mali0) -> PanVK, everything else (PowerVR of the Tensor G5) -> Android's own driver over the bridge (vkbridge/).
// /vendor/etc/gpu_backend may name a profile instead (docs/powervr.md). One that is not known, or that this phone cannot use, is left aside with a word in the log.
#pragma once
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace msh_gpu {
enum class Backend { Unsupported, Turnip, PanVK, Android };
enum class Wish { Auto, Taken, Unknown, Unusable };

inline constexpr const char* const wishFile = "/vendor/etc/gpu_backend";

inline constexpr bool strictPresentation(Backend b) noexcept {
    return b == Backend::Android;
}

inline constexpr const char* library(Backend b) noexcept {
    switch (b) {
    case Backend::Turnip: return "/vendor/lib64/passthrough/vulkan.tu.so";
    case Backend::PanVK: return "/vendor/lib64/passthrough/vulkan.mali.so";
    case Backend::Android: return "/vendor/lib64/passthrough/vulkan.android.so";
    case Backend::Unsupported: break;
    }
    return nullptr;
}

inline constexpr const char* name(Backend b) noexcept {
    switch (b) {
    case Backend::Turnip: return "turnip";
    case Backend::PanVK: return "panvk";
    case Backend::Android: return "android";
    case Backend::Unsupported: break;
    }
    return "none";
}

// The names a profile may have. Several mean the same driver: people know their phone's chip or GPU rather than the driver.
struct Profile { const char* word; Backend backend; };
inline constexpr Profile profiles[] = {
    {"turnip", Backend::Turnip}, {"adreno", Backend::Turnip},
    {"panvk", Backend::PanVK}, {"mali", Backend::PanVK},
    {"android", Backend::Android}, {"powervr", Backend::Android}, {"tensor-g5", Backend::Android},
};

struct Has { bool turnip, panvk, android; };   // device and library are both there
struct Choice { Backend backend = Backend::Unsupported; Wish wish = Wish::Auto; char word[32] = {}; };

// The first word of the file, in small letters. A line that begins with # is a remark.
inline void firstWord(const char* text, char (&out)[32]) noexcept {
    size_t n = 0;
    const char* p = text;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p != '#') break;
        while (*p && *p != '\n') p++;
    }
    for (; *p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && n < sizeof out - 1; p++)
        out[n++] = *p >= 'A' && *p <= 'Z' ? char(*p + 32) : *p;
    out[n] = 0;
}

inline Choice choose(const char* text, Has has) noexcept {
    auto usable = [&](Backend b) {
        return b == Backend::Turnip ? has.turnip : b == Backend::PanVK ? has.panvk : b == Backend::Android && has.android;
    };
    Choice c;
    firstWord(text ? text : "", c.word);
    if (c.word[0] && strcmp(c.word, "auto")) {
        c.wish = Wish::Unknown;
        for (auto& p : profiles) if (!strcmp(c.word, p.word)) {
            if (usable(p.backend)) { c.backend = p.backend; c.wish = Wish::Taken; return c; }
            c.wish = Wish::Unusable;
        }
    }
    constexpr Backend order[] = {Backend::Turnip, Backend::PanVK, Backend::Android};
    for (auto b : order) if (usable(b)) { c.backend = b; break; }
    return c;
}

inline const Choice& choice() noexcept {
    static const Choice cached = []() -> Choice {
        char text[256]{};
        int f = open(wishFile, O_RDONLY | O_CLOEXEC);
        if (f >= 0) { if (read(f, text, sizeof text - 1) < 0) text[0] = 0; close(f); }
        auto device = [](const char* path) { int d = open(path, O_RDWR | O_CLOEXEC); if (d >= 0) close(d); return d >= 0; };
        auto there = [](Backend b) { return !access(library(b), R_OK); };
        return choose(text, {device("/dev/kgsl-3d0") && there(Backend::Turnip),
                             device("/dev/mali0") && there(Backend::PanVK), there(Backend::Android)});
    }();
    return cached;
}
inline Backend detect() noexcept { return choice().backend; }

// One line for the GPU drivers' log (MESA_LOG_FILE, data/log/mesa.log). When the program that draws has crashed, the app shows the last lines there with "error:" in them (Monitor.kt).
// At most eight from one program: a connection that fails is tried again and again.
inline void logError(const char* what, const char* why) noexcept {
    static unsigned said;
    if (__atomic_fetch_add(&said, 1u, __ATOMIC_RELAXED) >= 8) return;
    const char* path = getenv("MESA_LOG_FILE");
    if (!path || !*path) return;
    char line[400];
    int n = snprintf(line, sizeof line, "MSH: error: %s: %s\n", what, why);
    if (n <= 0) return;
    if (n >= (int)sizeof line) { n = sizeof line - 1; line[n - 1] = '\n'; }
    int f = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (f < 0) return;
    (void)!write(f, line, (size_t)n);
    close(f);
}
} // namespace msh_gpu
