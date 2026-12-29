// Colour space, HDR and other metadata are shared through BufferHandle's
// reserved descriptors. Never put a lock in a graphics allocation: Android
// may map a DMA-BUF as non-cacheable memory, unsuitable for CPU atomics.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <time.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace msh_buffer {
struct Metadata {
    uint32_t owner;
    struct Entry { uint32_t key, len; uint8_t data[504]; };
    Entry e[15];
};

constexpr int tag = 0x4d534831;  // MSH1
constexpr int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;

inline int allocate_metadata() {
    int fd = (int)syscall(SYS_memfd_create, "msh-metadata", 3u); // MFD_CLOEXEC | MFD_ALLOW_SEALING
    if (fd < 0) return -1;
    if (ftruncate(fd, sizeof(Metadata)) || fcntl(fd, F_ADD_SEALS, seals) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

class Mapping {
    static bool acquire(Metadata* data) {
        const auto self = static_cast<uint32_t>(getpid());
        const timespec pause{0, 1000000L};
        for (unsigned attempt = 0; attempt < 168; ++attempt) {
            uint32_t owner = 0;
            if (__atomic_compare_exchange_n(&data->owner, &owner, self, false,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return true;
            if (attempt < 64) { sched_yield(); continue; }
            if (owner != self && (attempt % 16) == 0) {
                char path[40];
                snprintf(path, sizeof(path), "/proc/%u", owner);
                if (access(path, F_OK) < 0 && errno == ENOENT &&
                    __atomic_compare_exchange_n(&data->owner, &owner, self, false,
                                                __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                    return true;
            }
            nanosleep(&pause, nullptr);
        }
        return false;
    }

public:
    Metadata* m = nullptr;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    template<class Handle> explicit Mapping(const Handle& h) {
        if (h.reserveFds != 1 || h.reserveInts != 1 || h.reserve[1] != tag ||
            h.reserve[0] < 0 || h.reserve[0] == h.fd) return;
        const int fd = h.reserve[0];
        const int flags = fcntl(fd, F_GET_SEALS);
        struct stat st{};
        if (flags < 0 || (flags & seals) != seals || fstat(fd, &st) ||
            !S_ISREG(st.st_mode) || st.st_size != sizeof(Metadata)) return;
        void* p = mmap(nullptr, sizeof(Metadata), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) return;
        auto* data = static_cast<Metadata*>(p);
        if (acquire(data)) m = data;
        else munmap(p, sizeof(Metadata));
    }

    ~Mapping() {
        if (!m) return;
        __atomic_store_n(&m->owner, 0u, __ATOMIC_RELEASE);
        munmap(m, sizeof(Metadata));
    }
};
} // namespace msh_buffer
