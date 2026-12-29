// Run Android libvulkan in an ordinary bionic child process, and provide a
// Vulkan timeline semaphore + SYNC_FD fence bridge for display presentation.
#include "wire.h"
#include <android/log.h>
#include <dlfcn.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
#include <jni.h>
#include <new>
#include <atomic>
#include "disp.h"
#include "timeline.h"

#define WARN(...) __android_log_print(ANDROID_LOG_WARN, "AndroidVk", __VA_ARGS__)

static int cacheDir = -1;
static pthread_mutex_t cacheLock = PTHREAD_MUTEX_INITIALIZER;
extern "C" JNIEXPORT void JNICALL Java_moe_n4tsu_ash_Main_pipelineCache(JNIEnv* e, jclass, jstring path) {
    const char* name = path ? e->GetStringUTFChars(path, nullptr) : nullptr;
    int fd = name ? open(name, O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY | O_RDONLY) : -1;
    if (name) e->ReleaseStringUTFChars(path, name);
    pthread_mutex_lock(&cacheLock);
    if (cacheDir >= 0) close(cacheDir);
    cacheDir = fd;
    pthread_mutex_unlock(&cacheLock);
}
static int rendererCache(int socket) {
    struct ucred peer{};
    socklen_t size = sizeof peer;
    if (getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &peer, &size) || size != sizeof peer ||
        peer.uid != getuid() || peer.pid <= 0) return -1;
    char file[64], name[32]{};
    snprintf(file, sizeof file, "/proc/%d/comm", peer.pid);
    int fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    auto n = read(fd, name, sizeof name - 1);
    close(fd);
    if (n <= 0 || strcmp(name, "render_service\n")) return -1;
    pthread_mutex_lock(&cacheLock);
    int dir = cacheDir >= 0 ? fcntl(cacheDir, F_DUPFD_CLOEXEC, 5) : -1;
    pthread_mutex_unlock(&cacheLock);
    return dir;
}

extern "C" __attribute__((visibility("default"))) void android_vk_spawn(int s, uint64_t version) {
    if (version != protocol) {
        WARN("worker not started: the container speaks version %llu of the bridge, the app %llu", (unsigned long long)version, (unsigned long long)protocol);
        return;
    }
    Dl_info info{};
    if (!dladdr((void*)android_vk_spawn, &info) || !info.dli_fname) { WARN("worker not started: own library not found"); return; }
    const char* slash = strrchr(info.dli_fname, '/');
    if (!slash || info.dli_fname[0] != '/') { WARN("worker not started: no folder in %s", info.dli_fname); return; }
    char exe[PATH_MAX];
    if (snprintf(exe, sizeof exe, "%.*s/libandroidvk.so", int(slash - info.dli_fname), info.dli_fname) >= (int)sizeof exe) { WARN("worker not started: path too long"); return; }
    posix_spawn_file_actions_t actions;
    if (int e = posix_spawn_file_actions_init(&actions)) { WARN("worker not started: %s", strerror(e)); return; }
    int source = fcntl(s, F_DUPFD_CLOEXEC, 5);
    int r = source < 0 ? errno : posix_spawn_file_actions_adddup2(&actions, source, 3);
    int cache = rendererCache(s);
    if (!r && cache >= 0 && posix_spawn_file_actions_adddup2(&actions, cache, 4)) {
        close(cache); cache = -1;
    }
    pid_t child = 0;
    char arg1[] = "--fd", arg2[] = "3", path[] = "PATH=/system/bin";
    char arg3[] = "--cache";
    char* args[] = {exe, arg1, arg2, cache >= 0 ? arg3 : nullptr, nullptr};
    char* env[] = {path, nullptr};
    if (!r) r = posix_spawn(&child, exe, &actions, nullptr, args, env);
    posix_spawn_file_actions_destroy(&actions);
    if (source >= 0) close(source);
    if (cache >= 0) close(cache);
    int status = 0;
    if (!r) while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    if (r) WARN("worker %s not started: %s", exe, strerror(r));
    else if (WIFSIGNALED(status)) WARN("worker ended by signal %d", WTERMSIG(status));
    else if (status) WARN("worker ended with code %d", WEXITSTATUS(status));
}

struct AndroidDisplay : DTimeline {
    DisplayTimeline timeline;
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    std::atomic<unsigned> refs{1};
    uint64_t released = 0;
    bool failed = false;

    static void drop(DTimeline* base) {
        auto* a = static_cast<AndroidDisplay*>(base);
        if (--a->refs) return;
        a->timeline.closeDevice();
        pthread_mutex_destroy(&a->lock);
        free(a);
    }
    static int queue(DTimeline* base, u64 seq) {
        auto* a = static_cast<AndroidDisplay*>(base);
        pthread_mutex_lock(&a->lock);
        int fd = -1;
        if (!a->failed && seq == a->timeline.submitted + 1) fd = a->timeline.pending(seq);
        if (fd < 0) a->failed = true;
        else ++a->refs;
        pthread_mutex_unlock(&a->lock);
        return fd;
    }
    static bool complete(DTimeline* base, u64 seq, bool ok) {
        auto* a = static_cast<AndroidDisplay*>(base);
        pthread_mutex_lock(&a->lock);
        auto& t = a->timeline;
        if (!ok || seq <= t.done || seq - t.done > 16) a->failed = true;
        if (!a->failed) {
            a->released |= 1ull << (seq - t.done - 1);
            auto advance = t.done;
            while (a->released & 1) { advance++; a->released >>= 1; }
            if (advance > t.done && !t.signal(advance)) a->failed = true;
        }
        bool result = !a->failed;
        pthread_mutex_unlock(&a->lock);
        drop(base);
        return result;
    }
};

extern "C" __attribute__((visibility("default"))) DTimeline* android_vk_timeline() {
    auto* mem = calloc(1, sizeof(AndroidDisplay));
    if (!mem) return nullptr;
    auto* a = new(mem) AndroidDisplay;
    a->enqueue = AndroidDisplay::queue;
    a->release = AndroidDisplay::complete;
    a->detach = AndroidDisplay::drop;
    if (!a->timeline.init()) { AndroidDisplay::drop(a); return nullptr; }
    return a;
}
