// Reap sync_file copies that HarmonyOS's display service leaves open after parceling,
// using Linux 6.10+ F_DUPFD_QUERY to verify exact file identity before closing.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

namespace msh_gpu {
class FenceCopies {
#ifdef F_DUPFD_QUERY
    static constexpr int query = F_DUPFD_QUERY;
#else
    static constexpr int query = 1024 + 3;
#endif
    int handles[80]{};
    unsigned count = 0;

    static bool same(int reference, int copy) {
        int result;
        do result = fcntl(reference, query, copy); while (result < 0 && errno == EINTR);
        return result == 1;
    }
public:
    static bool supported(int fd) { return fd >= 0 && same(fd, fd); }

    int issue(int original) {
        if (count == sizeof(handles) / sizeof(*handles)) return -1;
        int fd = fcntl(original, F_DUPFD_CLOEXEC, 3);
        if (fd >= 0) handles[count++] = fd;
        return fd;
    }
    void retire(int original) {
        while (count) {
            int fd = handles[--count];
            if (same(original, fd)) close(fd);
        }
    }
};
} // namespace msh_gpu
