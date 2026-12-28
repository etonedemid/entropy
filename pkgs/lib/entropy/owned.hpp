// Author: etonedemid
// What the kernel lends and wants back. Move-only: one owner at a time, and the last one closes.
#pragma once
#include <algorithm>
#include <chrono>
#include <climits>
#include <unistd.h>
#include <utility>

namespace entropy {

class Fd {
    int fd = -1;
public:
    Fd() = default;
    explicit Fd(int from) noexcept : fd(from) {}
    Fd(Fd &&from) noexcept : fd(std::exchange(from.fd, -1)) {}
    Fd &operator=(Fd &&from) noexcept {
        if (this != &from) { reset(); fd = std::exchange(from.fd, -1); }
        return *this;
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() { reset(); }
    void reset() noexcept {
        if (fd >= 0) ::close(fd);
        fd = -1;
    }
    [[nodiscard]] int get() const noexcept { return fd; }
    [[nodiscard]] int release() noexcept { return std::exchange(fd, -1); }
    explicit operator bool() const noexcept { return fd >= 0; }
};

// One moment for a whole job, however many waits it is made of.
class Deadline {
    std::chrono::steady_clock::time_point at;
public:
    explicit Deadline(std::chrono::milliseconds from_now) : at(std::chrono::steady_clock::now() + from_now) {}
    [[nodiscard]] bool over() const { return std::chrono::steady_clock::now() >= at; }
    // What poll() takes: rounded up, so that a wait never ends just before the moment.
    [[nodiscard]] int left() const {
        auto ms = std::chrono::ceil<std::chrono::milliseconds>(at - std::chrono::steady_clock::now()).count();
        return static_cast<int>(std::clamp<long long>(ms, 0, INT_MAX));
    }
};

}
