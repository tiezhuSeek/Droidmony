// Which driver draws (drivers/gpu_backend.h): by the phone, and by the name in /vendor/etc/gpu_backend. On the computer: c++ -std=c++20 -Idrivers -o /tmp/backend tests/backend.cc && /tmp/backend
#include <cstdio>
#include <initializer_list>
#include "gpu_backend.h"
using namespace msh_gpu;
static int bad;
static void is(const char* what, const Choice& c, Backend b, Wish w) { if (c.backend != b || c.wish != w) { printf("%s: %s, wish %d\n", what, name(c.backend), int(c.wish)); bad++; } }
int main() {
    const Has adreno{true, false, true}, mali{false, true, true}, pixel{false, false, true}, nothing{};
    is("Adreno", choose("", adreno), Backend::Turnip, Wish::Auto); is("Mali", choose("", mali), Backend::PanVK, Wish::Auto);
    is("Tensor G5", choose("", pixel), Backend::Android, Wish::Auto); is("no file", choose(nullptr, pixel), Backend::Android, Wish::Auto); is("nothing", choose("", nothing), Backend::Unsupported, Wish::Auto);
    for (auto w : {"tensor-g5", "powervr", "android", "PowerVR\n", "  tensor-g5 \r\n", "# my phone\ntensor-g5\n"}) is(w, choose(w, pixel), Backend::Android, Wish::Taken);
    is("a Mali over the bridge", choose("android", mali), Backend::Android, Wish::Taken); is("auto", choose("auto\n", mali), Backend::PanVK, Wish::Auto); is("only a remark", choose("# powervr", mali), Backend::PanVK, Wish::Auto);
    is("Mali's on a Pixel 10", choose("mali", pixel), Backend::Android, Wish::Unusable); is("Adreno's on a Mali", choose("turnip", mali), Backend::PanVK, Wish::Unusable); is("bridge not there", choose("powervr", nothing), Backend::Unsupported, Wish::Unusable);
    is("a slip", choose("powervr2", mali), Backend::PanVK, Wish::Unknown); is("a part of a name", choose("not-mali", adreno), Backend::Turnip, Wish::Unknown);
    is("too long", choose("tensor-g5-and-a-very-long-tail-behind-it-that-does-not-fit", pixel), Backend::Android, Wish::Unknown);
    // what the app looks for in the log (Monitor.kt): one line, "error:" in it, not more than eight
    char f[] = "/tmp/backendXXXXXX"; int d = mkstemp(f); setenv("MESA_LOG_FILE", f, 1); char big[600]; memset(big, 'x', sizeof big - 1); big[599] = 0; logError("bridge", big); for (int i = 0; i < 20; i++) logError("bridge", "why");
    char t[4096]{}; if (read(d, t, sizeof t - 1) <= 0) bad++; int lines = 0; for (char* p = t; *p; p++) lines += *p == '\n'; if (lines != 8 || !strstr(t, "\nMSH: error: bridge: why\n")) { printf("log: %d lines\n", lines); bad++; } close(d); unlink(f);
    puts(bad ? "NOT RIGHT" : "all right"); return bad != 0;
}
