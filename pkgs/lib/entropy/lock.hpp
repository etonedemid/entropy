// Author: etonedemid
// A lock on a file (flock), which goes when its owner does, however that ends. Scripts take the same ones.
#pragma once
#include "files.hpp"
#include "waker.hpp"
#include <sys/file.h>

namespace entropy {

class Lock {
    Fd fd;
    explicit Lock(Fd from) : fd(std::move(from)) {}
public:
    // Waits until DEADLINE. Who waits longest is not always next: the kernel gives a free lock to whoever asks at that moment. Where the
    // order counts, the one who gets it has to look whether it is too late (entropy-theme's change.cpp does).
    static Result<Lock> take(const std::string &path, const Deadline &deadline) {
        // One that is there is only opened to be read, which is enough: in /tmp it may be somebody else's.
        Fd fd(open_raw(AT_FDCWD, path, O_RDONLY | O_NONBLOCK | O_NOCTTY));
        if (!fd && errno == ENOENT) fd = Fd(open_raw(AT_FDCWD, path, O_RDWR | O_CREAT | O_NOCTTY));
        if (!fd) return failed(errno, "cannot open the lock", path);
        if (!::flock(fd.get(), LOCK_EX | LOCK_NB)) return Lock(std::move(fd));
        if (errno != EWOULDBLOCK && errno != EINTR) return failed(errno, "cannot lock", path);
        Waker waker(deadline);
        if (!waker) return failed(errno, "cannot wait for", path);
        while (::flock(fd.get(), LOCK_EX)) {
            if (errno != EINTR) return failed(errno, "cannot lock", path);
            if (deadline.over()) return fail("somebody holds " + path + " for too long");
        }
        return Lock(std::move(fd));
    }
    void release() { fd.reset(); }
};

}
