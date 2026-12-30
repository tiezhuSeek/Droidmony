// Data transport shared by the two Vulkan endpoints.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>

static constexpr uint32_t protocol = 0x56340204, capacity = 16u << 20, maxFiles = 8;
struct alignas(8) Command { uint32_t op, bytes; };
struct Packet { uint32_t version, bytes; int64_t result; uint64_t transfer; };
struct Files {
    int fds[maxFiles];
    unsigned count = 0;
    bool put(int fd) {
        if (count >= maxFiles || fd < 0) return false;
        fds[count++] = fd;
        return true;
    }
    void release() {
        for (unsigned i = 0; i < count; i++) if (fds[i] >= 0) close(fds[i]);
        count = 0;
    }
};

static int sharedPages(const char* name, size_t bytes) {
    int fd = (int)syscall(SYS_memfd_create, name, 3u); // CLOEXEC | ALLOW_SEALING
    if (fd < 0) return -1;
    if (ftruncate(fd, bytes) || fcntl(fd, F_ADD_SEALS, F_SEAL_SEAL | F_SEAL_GROW | F_SEAL_SHRINK)) {
        close(fd);
        return -1;
    }
    return fd;
}
static bool sendPacket(int socket, const Packet& p, const Files& f) {
    if (f.count > maxFiles) return false;
    iovec i{(void*)&p, sizeof p};
    msghdr m{}; m.msg_iov = &i; m.msg_iovlen = 1;
    alignas(8) char ancillary[CMSG_SPACE(sizeof(f.fds))] = {};
    if (f.count) {
        m.msg_control = ancillary; m.msg_controllen = CMSG_SPACE(sizeof(int) * f.count);
        auto* c = CMSG_FIRSTHDR(&m); c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int) * f.count);
        memcpy(CMSG_DATA(c), f.fds, sizeof(int) * f.count);
    }
    ssize_t n;
    do n = sendmsg(socket, &m, MSG_NOSIGNAL); while (n < 0 && errno == EINTR);
    return n == sizeof p;
}
static bool receivePacket(int socket, Packet& p, Files& f) {
    iovec i{&p, sizeof p};
    msghdr m{}; m.msg_iov = &i; m.msg_iovlen = 1;
    alignas(8) char ancillary[CMSG_SPACE(sizeof(f.fds))] = {};
    m.msg_control = ancillary; m.msg_controllen = sizeof ancillary;
    ssize_t n;
    do n = recvmsg(socket, &m, MSG_CMSG_CLOEXEC); while (n < 0 && errno == EINTR);
    if (n <= 0) return false;
    for (auto* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len < CMSG_LEN(0)) continue;
        unsigned count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        auto* values = (int*)CMSG_DATA(c);
        for (unsigned j = 0; j < count; j++) if (!f.put(values[j])) close(values[j]);
    }
    if (n != sizeof p || p.version != protocol || (m.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) {
        f.release();
        return false;
    }
    return true;
}

#if defined(__aarch64__)
static inline uint64_t mailboxTicks() {
    uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v;
}
static inline uint64_t mailboxFreq() {
    uint64_t v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v;
}
static inline uint32_t mailboxWait(uint32_t* addr) {
    uint32_t s = __atomic_load_n(addr, __ATOMIC_ACQUIRE);
    if (s) return s;
    for (unsigned i = 0; i < 64; ++i) {
        __asm__ volatile("yield");
        s = __atomic_load_n(addr, __ATOMIC_ACQUIRE);
        if (s) return s;
    }
    const uint64_t freq = mailboxFreq();
    if (freq) {
        const uint64_t deadline = mailboxTicks() + freq / 5000; // 200 us low-power WFE window
        while (mailboxTicks() < deadline) {
            uint32_t v;
            __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(v) : "r"(addr) : "memory");
            if (v) {
                __asm__ volatile("clrex" ::: "memory");
                return v;
            }
            __asm__ volatile("wfe" ::: "memory");
        }
    }
    return __atomic_load_n(addr, __ATOMIC_ACQUIRE);
}
#endif

struct alignas(64) Mailbox {
    enum : uint32_t { Open, Waiting, Posted, ViaSocket };
    uint32_t state;
    Packet payload;

    bool send(int socket, const Packet& p, const Files& f) {
        uint32_t was = Open;
        if (!f.count) {
            payload = p;
            if (__atomic_compare_exchange_n(&state, &was, Posted, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
                return true;
        } else {
            __atomic_compare_exchange_n(&state, &was, ViaSocket, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
        }
        return sendPacket(socket, p, f);
    }
    bool receive(int socket, Packet& p, Files& f, unsigned* quick = nullptr) {
#if defined(__aarch64__)
        uint32_t s = mailboxWait(&state);
#else
        uint32_t s = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
        for (unsigned i = 0; !s && i < 1024; ++i) {
#if defined(__x86_64__)
            __asm__ volatile("pause");
#endif
            s = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
        }
#endif
        if (!s && __atomic_compare_exchange_n(&state, &s, Waiting, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            s = Waiting;
        bool ok = false;
        if (s == Posted) {
            if (quick) ++*quick;
            p = payload;
            ok = p.version == protocol;
        } else if (s == Waiting || s == ViaSocket) {
            ok = receivePacket(socket, p, f);
        }
        __atomic_store_n(&state, Open, __ATOMIC_RELEASE);
        return ok;
    }
};

struct RequirementResult {
    enum : uint32_t { None, Buffer, Image };
    uint64_t size, alignment;
    uint32_t types, kind;
};
struct Exchange { Mailbox request, response; RequirementResult requirements; };
static constexpr size_t wireBytes = capacity + 4096;
static_assert(sizeof(Exchange) <= wireBytes - capacity);
static inline Exchange& exchangeAt(uint8_t* base) {
    return *reinterpret_cast<Exchange*>(base + capacity);
}
