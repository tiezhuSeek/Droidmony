// Vulkan ICD for the OHOS side of the Android bridge.
#define VK_NO_PROTOTYPES
#include "wire.h"
#include <vulkan/vk_icd.h>
#include "link.h"
#include "gpu_backend.h"

struct Guard {
    pthread_mutex_t* m;
    Guard(pthread_mutex_t& mutex) : m(&mutex) { pthread_mutex_lock(m); }
    ~Guard() { pthread_mutex_unlock(m); }
};

struct Proxy {
    VK_LOADER_DATA loader;
    uint64_t token;
    Proxy* next;
    uint8_t* stream;
    uint32_t reserved, used;
    VkCommandPool pool;
};
static Proxy* proxies[2048];
static pthread_mutex_t proxyLock = PTHREAD_MUTEX_INITIALIZER;
static void* proxy(uint64_t token) {
    if (!token) return nullptr;
    Guard g(proxyLock);
    auto& head = proxies[token % 2048];
    for (auto* p = head; p; p = p->next) if (p->token == token) return p;
    auto* p = (Proxy*)calloc(1, sizeof(Proxy));
    if (!p) return nullptr;
    set_loader_magic_value(p);
    p->token = token; p->next = head; head = p;
    return p;
}
static void discardProxy(void* key) {
    if (!key) return;
    auto* t = (Proxy*)key;
    Guard g(proxyLock);
    for (auto** p = &proxies[t->token % 2048]; *p; p = &(*p)->next) if (*p == t) {
        *p = t->next; free(t->stream); free(t); return;
    }
}
static void discardPool(VkCommandPool pool) {
    Guard g(proxyLock);
    for (auto& head : proxies) for (auto** at = &head; *at;) {
        auto* p = *at;
        if (p->pool == pool) { *at = p->next; free(p->stream); free(p); }
        else at = &p->next;
    }
}

static pthread_mutex_t connection = PTHREAD_MUTEX_INITIALIZER;
static int service = -1;
static pid_t creator, renderer;
static bool attach(int socket, int fd) {
    Guard g(connection);
    auto self = getpid();
    if (service >= 0 && creator != self) { close(service); service = -1; }
    if (service < 0) {
        int s = d_connect();
        if (s < 0) { msh_gpu::logError("Android Vulkan bridge: no connection to the app", strerror(errno)); return false; }
        DMsg m{}; m.type = D_VULKAN; m.seq = protocol;
        Packet reply{}; Files noFiles{};
        pollfd ready{s, POLLIN, 0};
        const char* why = nullptr;
        if (!d_send(s, m, D_HEAD, nullptr, 0)) why = "the app does not take the request";
        else if (poll(&ready, 1, 8000) <= 0) why = "Android's worker does not answer within 8 s";
        else if (!receivePacket(s, reply, noFiles)) why = "Android's worker did not start (logcat, tag AndroidVk)";
        else if (reply.result != 0 || noFiles.count) why = "Android's worker gave a wrong answer";
        if (why) {
            msh_gpu::logError("Android Vulkan bridge", why);
            noFiles.release(); close(s); return false;
        }
        __atomic_store_n(&renderer, reply.transfer == 1 ? self : 0, __ATOMIC_RELEASE);
        creator = self; service = s;
    }
    Files pair; pair.put(socket); pair.put(fd);
    return sendPacket(service, {protocol, capacity, 0, 0}, pair);
}

template<class T> struct List {
    T* p = nullptr;
    uint32_t count = 0, allocated = 0;
    bool add(T obj) {
        if (count == allocated) {
            auto n = allocated ? allocated * 2 : 16;
            if (n > 524288) return false;
            auto* q = (T*)realloc(p, n * sizeof(T));
            if (!q) return false;
            p = q; allocated = n;
        }
        p[count++] = obj;
        return true;
    }
    void clear() { count = 0; }
    void destroy() { free(p); }
};

struct PendingCalls {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pid_t owner = 0;
    uint32_t pending = 0;
    unsigned retirements = 0;
    bool failed = false;
    alignas(8) uint8_t bytes[128u << 10];
    static bool delay(Op op) {
        return op == OP_UpdateDescriptorSets || op == OP_DestroyFramebuffer ||
               op == OP_DestroyImageView || op == OP_DestroyBufferView || op == OP_DestroySampler;
    }
    static bool retired(Op op) {
        return op == OP_DestroyImage || op == OP_DestroyBuffer ||
               op == OP_DestroyFence || op == OP_DestroySemaphore;
    }
    static bool independent(Op op) {
        switch (op) {
            case OP_CreateImageView: case OP_CreateFramebuffer: case OP_CreateSampler:
            case OP_CreateRenderPass: case OP_CreateRenderPass2: case OP_CreateSemaphore:
            case OP_CreateBuffer: case OP_CreateImage: case OP_CreateFence:
            case OP_CreateDescriptorPool: case OP_AllocateDescriptorSets:
            case OP_GetFenceStatus: case OP_GetBufferMemoryRequirements:
            case OP_BeginCommandBuffer: case OP_ResetCommandBuffer:
                return true;
            default: return false;
        }
    }
};
static PendingCalls updates;

struct Wire : Cursor {
    struct Copy { void* to; void* from; size_t size; };
    struct Result { uint64_t* values; size_t count; uint32_t* limit; };
    struct Restore { void* target; void* original; };
    List<Copy> outputs;
    List<Result> wrapped;
    List<Restore> skipped;
    Files request;
    unsigned consumeMask = 0;
    int socketFd = -1, mapFd = -1;
    int* fdOutput = nullptr;
    uint64_t mapSize = 0;
    pid_t owner = 0;
    bool dead = false, absolute = false;
    struct Recent {
        VkDevice device;
        uint64_t id;
        RequirementResult req;
        bool read(uint32_t kind, VkDevice d, uint64_t resource, VkMemoryRequirements* dst) const {
            if (!dst || kind != req.kind || d != device || resource != id || !req.size ||
                !req.alignment || !req.types) return false;
            *dst = {req.size, req.alignment, req.types};
            return true;
        }
    } recent{};

    bool open() {
        int fd = sharedPages("msh-vk", wireBytes);
        if (fd < 0) return false;
        int ends[2] = {-1, -1};
        void* ptr = mmap(nullptr, wireBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        bool success = ptr != MAP_FAILED && !socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends)
            && attach(ends[1], fd);
        if (ends[1] >= 0) close(ends[1]);
        close(fd);
        if (success) { base = (uint8_t*)ptr; socketFd = ends[0]; owner = getpid(); return true; }
        if (ptr != MAP_FAILED) munmap(ptr, wireBytes);
        if (ends[0] >= 0) close(ends[0]);
        return false;
    }
    void destroy() {
        if (socketFd >= 0) close(socketFd);
        if (mapFd >= 0) close(mapFd);
        if (base) munmap(base, wireBytes);
        outputs.destroy(); wrapped.destroy(); skipped.destroy();
    }
    void* block(void* field, size_t count, size_t bytes, bool output) {
        auto* original = pointer(field);
        if (!original || !count) { assign(field, nullptr); return nullptr; }
        if (!bytes || count > capacity / bytes) { ok = false; return nullptr; }
        size_t n = count * bytes;
        auto* p = take(n); if (!p) return nullptr;
        memcpy(p, original, n);
        if (output && !outputs.add({original, p, n})) ok = false;
        return p;
    }
    VkStructureType peek(void* slot) { return ((VkBaseInStructure*)pointer(slot))->sType; }
    bool skip(void* slot) {
        auto* current = (VkBaseInStructure*)pointer(slot);
        if (!skipped.add({slot, current})) { ok = false; return false; }
        assign(slot, current->pNext);
        return more(slot);
    }
    void string(void* slot) {
        if (!more(slot)) return;
        auto* s = (const char*)pointer(slot);
        size_t len = strnlen(s, 65536) + 1;
        if (len > 65536) { ok = false; return; }
        auto* n = (uint64_t*)take(8);
        if (n) *n = len;
        block(slot, len, 1, false);
    }
    template<class T> void handle(T& h, Kind, bool dispatch) {
        if (h && dispatch) h = (T)((Proxy*)h)->token;
    }
    template<class T> void returnHandles(T* p, size_t n, Kind, bool dispatch) {
        if (dispatch && !wrapped.add({(uint64_t*)p, n, nullptr})) ok = false;
        memset(p, 0, n * sizeof(T));
    }
    void group(uint32_t& count, VkPhysicalDevice* p) {
        if (!wrapped.add({(uint64_t*)p, VK_MAX_DEVICE_GROUP_SIZE, &count})) ok = false;
    }
    void inFd(int& fd, bool consume) {
        if (fd < 0) return;
        if (!request.put(fd)) { ok = false; return; }
        if (consume) consumeMask |= 1u << (request.count - 1);
    }
    void outFd(void* field) {
        fdOutput = (int*)pointer(field);
        if (auto* p = (int*)block(field, 1, sizeof(int), false)) *p = -1;
    }
    void reset() {
        outputs.clear(); wrapped.clear(); skipped.clear();
        consumeMask = 0; request.count = 0; fdOutput = nullptr;
        pos = 0; depth = 0; ok = true;
    }
    bool flushLocked() {
        if (owner != updates.owner) {
            updates.owner = owner;
            updates.retirements = 0;
            __atomic_store_n(&updates.pending, 0, __ATOMIC_RELEASE);
            updates.failed = false;
        }
        auto n = __atomic_load_n(&updates.pending, __ATOMIC_RELAXED);
        if (!n || updates.failed) return !updates.failed;
        size_t bytes = pos < n ? pos : n;
        auto* saved = bytes ? (uint8_t*)malloc(bytes) : nullptr;
        if (bytes && !saved) return false;
        if (bytes) memcpy(saved, base, bytes);
        memcpy(base, updates.bytes, n);
        auto& exchange = exchangeAt(base);
        Packet response{}; Files files;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        bool sent = exchange.request.send(socketFd, {protocol, n, 0, 0}, {}) &&
            exchange.response.receive(socketFd, response, files) &&
            !response.result && !files.count;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        files.release();
        if (bytes) { memcpy(base, saved, bytes); free(saved); }
        if (!sent) { updates.failed = true; return false; }
        updates.retirements = 0;
        __atomic_store_n(&updates.pending, 0, __ATOMIC_RELEASE);
        return true;
    }
    bool drain() {
        if (!__atomic_load_n(&updates.pending, __ATOMIC_ACQUIRE)) return true;
        Guard guard(updates.lock);
        return flushLocked();
    }
    int64_t defer(bool retirement) {
        Guard guard(updates.lock);
        auto n = __atomic_load_n(&updates.pending, __ATOMIC_RELAXED);
        if (updates.owner != owner || updates.failed || pos > sizeof(updates.bytes) - n ||
            request.count || fdOutput || outputs.count) {
            if (!flushLocked()) { dead = true; reset(); return failed; }
            n = 0;
            if (pos > sizeof(updates.bytes) || request.count || fdOutput || outputs.count) return submit();
        }
        memcpy(updates.bytes + n, base, pos);
        __atomic_store_n(&updates.pending, uint32_t(n + pos), __ATOMIC_RELEASE);
        reset();
        if (retirement && ++updates.retirements >= 8 && !flushLocked()) {
            dead = true; return failed;
        }
        return 0;
    }
    int64_t submit() {
        if (!pos) return 0;
        if (!ok || dead) { reset(); return failed; }
        Packet response{}; Files reply;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        auto& exchange = exchangeAt(base);
        if (!exchange.request.send(socketFd, {protocol, (uint32_t)pos, 0, 0}, request) ||
            !exchange.response.receive(socketFd, response, reply) || reply.count > 1) {
            reply.release(); dead = true; reset(); return failed;
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (response.result == 0) {
            for (unsigned i = 0; i < request.count; i++) if (consumeMask & (1u << i)) close(request.fds[i]);
        }
        if (fdOutput) {
            *fdOutput = reply.count ? reply.fds[0] : -1; reply.count = 0;
        } else if (reply.count && response.transfer) {
            if (mapFd >= 0) close(mapFd);
            mapFd = reply.fds[0]; mapSize = response.transfer; absolute = response.bytes == 1; reply.count = 0;
        }
        reply.release();
        while (skipped.count) { auto r = skipped.p[--skipped.count]; assign(r.target, r.original); }
        if (response.result >= 0) {
            for (unsigned i = 0; i < wrapped.count; i++) {
                auto& r = wrapped.p[i];
                size_t n = r.limit && *r.limit < r.count ? *r.limit : r.count;
                for (size_t j = 0; j < n; j++) r.values[j] = (uint64_t)proxy(r.values[j]);
            }
            for (unsigned i = 0; i < outputs.count; i++) {
                auto& r = outputs.p[i];
                memcpy(r.to, r.from, r.size);
            }
        }
        reset();
        return response.result;
    }
};
#include "walk.inc"

static pthread_key_t key;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void closeWire(void* p) { auto* w = (Wire*)p; w->destroy(); delete w; }
static void makeKey() { pthread_key_create(&key, closeWire); }
static Wire* channel(bool recording = false) {
    pthread_once(&once, makeKey);
    auto* w = (Wire*)pthread_getspecific(key);
    if (w && !recording && w->owner != getpid()) { closeWire(w); w = nullptr; pthread_setspecific(key, nullptr); }
    if (!w) {
        w = new Wire;
        if (!w || !w->open()) { delete w; return nullptr; }
        pthread_setspecific(key, w);
    }
    return w;
}

template<class T> static int64_t sendRaw(Wire* w, Op op, T& args, bool batch) {
    bool retire = false;
    if constexpr (requires { args.pAllocator; }) {
        retire = PendingCalls::retired(op) && !args.pAllocator &&
                 __atomic_load_n(&renderer, __ATOMIC_ACQUIRE) == w->owner;
    }
    bool delay = !batch && (retire || PendingCalls::delay(op));
    if (!batch && !delay && !PendingCalls::independent(op) && !w->drain()) {
        w->dead = true; return failed;
    }
    Proxy* queue = nullptr;
    if constexpr (requires { args.commandBuffer; }) {
        queue = (Proxy*)args.commandBuffer;
        if (!queue) return failed;
        if (op == OP_BeginCommandBuffer || op == OP_ResetCommandBuffer) queue->used = 0;
    }
    if (op == OP_EndCommandBuffer && queue && queue->used) {
        memcpy(w->base, queue->stream, queue->used); w->pos = queue->used; queue->used = 0;
    }
    auto* cmd = (Command*)w->take(sizeof(Command));
    auto* a = (T*)w->take(sizeof(T));
    if (!a || !cmd) { w->reset(); return failed; }
    *a = args;
    walk(*w, *a, false);
    if (!w->ok) { w->reset(); w->dead = true; return failed; }
    cmd->op = op;
    cmd->bytes = w->pos - size_t((uint8_t*)cmd - w->base);
    if (delay) return w->defer(retire);
    if (batch && queue && !w->request.count && !w->outputs.count && !w->fdOutput) {
        if (queue->used + w->pos > (128u << 10)) {
            if (!w->drain()) { w->dead = true; w->reset(); return failed; }
            int64_t code = 0;
            if (queue->used) {
                uint8_t* saved = (uint8_t*)malloc(w->pos);
                if (!saved) { w->reset(); return VK_ERROR_OUT_OF_HOST_MEMORY; }
                size_t n = w->pos;
                memcpy(saved, w->base, n); memcpy(w->base, queue->stream, queue->used);
                w->pos = queue->used; queue->used = 0;
                w->skipped.clear(); code = w->submit();
                memcpy(w->base, saved, n); w->pos = n; free(saved);
            }
            if (code < 0) { w->reset(); return code; }
            if (w->pos > (128u << 10)) return w->submit();
        }
        if (queue->used + w->pos > queue->reserved) {
            uint32_t n = queue->reserved ? queue->reserved : 1024u;
            while (n < queue->used + w->pos) n *= 2;
            auto* p = (uint8_t*)realloc(queue->stream, n);
            if (!p) { w->reset(); return VK_ERROR_OUT_OF_HOST_MEMORY; }
            queue->stream = p; queue->reserved = n;
        }
        memcpy(queue->stream + queue->used, w->base, w->pos);
        queue->used += w->pos;
        w->reset(); return 0;
    }
    auto res = w->submit();
    if constexpr (__is_same(T, AAllocateCommandBuffers)) {
        if (!res) {
            Guard g(proxyLock);
            for (unsigned j = 0; j < args.pAllocateInfo->commandBufferCount; j++) {
                auto* p = (Proxy*)args.pCommandBuffers[j];
                if (p) p->pool = args.pAllocateInfo->commandPool;
            }
        }
    }
    if constexpr (__is_same(T, ADestroyCommandPool)) {
        if (!res && args.commandPool) discardPool(args.commandPool);
    }
    if constexpr (__is_same(T, AFreeCommandBuffers)) {
        for (unsigned j = 0; j < args.commandBufferCount; j++) discardProxy(args.pCommandBuffers[j]);
    }
    return res;
}

#include "recycle.h"
struct RetireObjects {
    Wire* w;
    void view(VkDevice device, VkImageView v) {
        ADestroyImageView call{device, v, nullptr};
        if (sendRaw(w, OP_DestroyImageView, call, false)) w->dead = true;
    }
    void frame(VkDevice device, VkFramebuffer f) {
        ADestroyFramebuffer call{device, f, nullptr};
        if (sendRaw(w, OP_DestroyFramebuffer, call, false)) w->dead = true;
    }
};
static pthread_mutex_t recycleLock = PTHREAD_MUTEX_INITIALIZER;
static RenderPool<512> pool;
static pid_t poolOwner;
static bool privateData;

template<class T> static int64_t sendCall(Op op, T& a, bool batch) {
    auto* w = channel(batch);
    if (!w || w->dead) return failed;
    if constexpr (__is_same(T, AGetBufferMemoryRequirements)) {
        if (w->recent.read(RequirementResult::Buffer, a.device, (uint64_t)a.buffer, a.pMemoryRequirements)) {
            w->recent.req.kind = 0; return 0;
        }
    } else if constexpr (__is_same(T, AGetImageMemoryRequirements)) {
        if (w->recent.read(RequirementResult::Image, a.device, (uint64_t)a.image, a.pMemoryRequirements)) {
            w->recent.req.kind = 0; return 0;
        }
    }
    w->recent.req.kind = 0;
    if constexpr (__is_same(T, ACreateBuffer) || __is_same(T, ACreateImage)) {
        auto result = sendRaw(w, op, a, batch);
        if (!result && a.pCreateInfo && !a.pCreateInfo->flags && !a.pCreateInfo->pNext) {
            uint64_t id = 0;
            if constexpr (__is_same(T, ACreateBuffer)) { if (a.pBuffer) id = (uint64_t)*a.pBuffer; }
            else if (a.pImage) id = (uint64_t)*a.pImage;
            if (id) w->recent = {a.device, id, exchangeAt(w->base).requirements};
        }
        return result;
    }
    constexpr bool privacy = __is_same(T, ACreatePrivateDataSlot) || __is_same(T, ASetPrivateData);
    if constexpr (privacy || __is_same(T, ACreateImageView) || __is_same(T, ACreateFramebuffer) ||
                  __is_same(T, ADestroyImageView) || __is_same(T, ADestroyFramebuffer) ||
                  __is_same(T, ADestroyImage) || __is_same(T, ADestroyRenderPass) || __is_same(T, ADestroyDevice)) {
        if (__atomic_load_n(&renderer, __ATOMIC_ACQUIRE) == w->owner) {
            Guard g(recycleLock);
            if (poolOwner != w->owner) {
                poolOwner = w->owner; memset(&pool, 0, sizeof pool); privateData = false;
            }
            RetireObjects out{w};
            if constexpr (privacy) {
                pool.clear(out); privateData = true;
            } else if (!privateData && a.device && (!pool.device || pool.device == a.device)) {
                if constexpr (__is_same(T, ACreateImageView)) {
                    if (!a.pAllocator && a.pCreateInfo && a.pView && pool.plain(*a.pCreateInfo)) {
                        pool.device = a.device;
                        if (pool.lend(pool.views, *a.pCreateInfo, a.pView)) return VK_SUCCESS;
                        auto r = sendRaw(w, op, a, batch);
                        if (!r) pool.add(out, *a.pCreateInfo, *a.pView);
                        return r;
                    }
                } else if constexpr (__is_same(T, ACreateFramebuffer)) {
                    if (!a.pAllocator && a.pCreateInfo && a.pFramebuffer && pool.plain(*a.pCreateInfo)) {
                        pool.device = a.device;
                        if (pool.lend(pool.frames, *a.pCreateInfo, a.pFramebuffer)) return VK_SUCCESS;
                        auto r = sendRaw(w, op, a, batch);
                        if (!r) pool.add(out, *a.pCreateInfo, *a.pFramebuffer);
                        return r;
                    }
                } else if constexpr (__is_same(T, ADestroyFramebuffer)) {
                    if (!a.pAllocator && pool.retire(pool.frames, a.framebuffer)) return 0;
                } else if constexpr (__is_same(T, ADestroyImageView)) {
                    if (!a.pAllocator && pool.retire(pool.views, a.imageView)) return 0;
                    pool.removeView(out, a.imageView);
                } else if constexpr (__is_same(T, ADestroyImage)) pool.removeImage(out, a.image);
                else if constexpr (__is_same(T, ADestroyRenderPass)) pool.removePass(out, a.renderPass);
                else if constexpr (__is_same(T, ADestroyDevice)) pool.clear(out);
            }
        }
    }
    return w->dead ? failed : sendRaw(w, op, a, batch);
}

struct Mapping { VkDeviceMemory memory; uint64_t size; void* ptr; Mapping* next; };
static Mapping* mapped;
static pthread_mutex_t mapLock = PTHREAD_MUTEX_INITIALIZER;
template<class F> static VkResult mapShared(VkDeviceMemory mem, uint64_t offset, uint64_t, void** out, F fn) {
    auto r = fn();
    if (r != VK_SUCCESS) return r;
    auto* w = channel(); if (!w || w->mapFd < 0 || !w->mapSize) return VK_ERROR_MEMORY_MAP_FAILED;
    auto page = (uint64_t)sysconf(_SC_PAGESIZE);
    uint64_t at = w->absolute ? offset : 0;
    auto delta = at % page;
    auto* p = mmap(nullptr, w->mapSize + delta, PROT_READ | PROT_WRITE, MAP_SHARED, w->mapFd, at - delta);
    close(w->mapFd); w->mapFd = -1;
    if (p == MAP_FAILED) return VK_ERROR_MEMORY_MAP_FAILED;
    auto* m = new Mapping{mem, w->mapSize + delta, p, nullptr};
    { Guard g(mapLock); m->next = mapped; mapped = m; }
    *out = (uint8_t*)p + delta; return VK_SUCCESS;
}
static void unmapShared(VkDeviceMemory mem) {
    Guard g(mapLock);
    for (auto** i = &mapped; *i; i = &(*i)->next) if ((*i)->memory == mem) {
        auto* m = *i; *i = m->next;
        munmap(m->ptr, m->size); delete m; return;
    }
}

struct Entry { const char* name; PFN_vkVoidFunction proc; int level; };
#include "client.inc"
static PFN_vkVoidFunction lookup(const char* name, int level) {
    if (!name) return nullptr;
    unsigned lo = 0, hi = sizeof(procList) / sizeof(*procList);
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2; int n = strcmp(procList[mid].name, name);
        if (!n) return procList[mid].level <= level ? procList[mid].proc : nullptr;
        if (n < 0) lo = mid + 1; else hi = mid;
    }
    return nullptr;
}
static PFN_vkVoidFunction VKAPI_CALL deviceProc(VkDevice, const char* name) {
    if (name && !strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)deviceProc;
    return lookup(name, 2);
}
EXPORT PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char* name) {
    if (!name) return nullptr;
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)vk_icdGetInstanceProcAddr;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)deviceProc;
    return lookup(name, instance ? 2 : 0);
}
EXPORT PFN_vkVoidFunction vk_icdGetPhysicalDeviceProcAddr(VkInstance, const char* name) {
    return lookup(name, 1);
}
EXPORT VkResult vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* v) { if (*v > 5) *v = 5; return VK_SUCCESS; }
