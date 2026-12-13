#include "thread_controller.h"
#include <cerrno>
#include <sys/syscall.h>
#include <unistd.h>

namespace winlite::guest {

// The controller only enables placement for up to 62 CPUs.
int setAffinity(pid_t tid, uint64_t mask) {
    if (tid <= 0 || !mask) return -EINVAL;
    return syscall(SYS_sched_setaffinity, tid, sizeof(mask), &mask) ? -errno : 0;
}

uint64_t getAffinity(pid_t tid) {
    uint64_t mask{};
    if (tid <= 0 || syscall(SYS_sched_getaffinity, tid, sizeof(mask), &mask) < 0) return 0;
    return mask;
}

} // namespace winlite::guest
