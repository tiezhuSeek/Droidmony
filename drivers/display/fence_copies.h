// Reap sync_file copies that HarmonyOS's display service leaves open after parceling,
// using Linux 6.10+ F_DUPFD_QUERY when available or a two-value F_SETSIG/F_GETSIG probe
// on older kernels (e.g. Linux 6.1) to verify exact open-file-description identity.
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
        if (reference < 0 || copy < 0) return false;
        int result;
        do result = fcntl(reference, query, copy); while (result < 0 && errno == EINTR);
        if (result >= 0) return result == 1;
        if (errno != EINVAL) return false;
        // Linux < 6.10: F_SETSIG(10)/F_GETSIG(11) targets struct file->f_owner.signum on the
        // shared open file description. Two distinct values prove exact identity with no false positives.
        if (fcntl(reference, 10, 41) < 0) return false;
        int a = fcntl(copy, 11);
        if (a != 41 || fcntl(reference, 10, 42) < 0) {
            fcntl(reference, 10, 0);
            return false;
        }
        int b = fcntl(copy, 11);
        fcntl(reference, 10, 0);
        return b == 42;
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
