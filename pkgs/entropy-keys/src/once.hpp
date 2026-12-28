// Author: etonedemid
// A key that is held down comes 40 times a second. The scripts' lock files: who comes while another one works has nothing to do.
#pragma once
#include "places.hpp"
#include <optional>
#include <sys/file.h>

namespace keys {

// Nothing when somebody else has it. Closing it gives it back. Where no such file can be made it is empty, and the key works without.
inline std::optional<entropy::Fd> only_one(const std::string &path) {
    entropy::Fd fd(entropy::open_raw(AT_FDCWD, path, O_RDONLY | O_NONBLOCK | O_NOCTTY));
    if (!fd && errno == ENOENT) fd = entropy::Fd(entropy::open_raw(AT_FDCWD, path, O_RDWR | O_CREAT | O_NOCTTY));
    if (fd && ::flock(fd.get(), LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK) return std::nullopt;
    return fd;
}

}
