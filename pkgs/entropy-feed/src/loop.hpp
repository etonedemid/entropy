// Author: etonedemid
// The one loop everything waits in: poll(), and nothing that wakes it but the kernel or a timer somebody asked for. What is asked for
// here belongs to a place in the shell. What goes wrong in a callback ends that place's work and nobody else's; and a callback that
// takes the program down, or never returns, leaves the name of its place behind, so that the shell can go on without that one.
#pragma once
#include <array>
#include <chrono>
#include <csignal>
#include <entropy/error.hpp>
#include <entropy/owned.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <vector>

namespace feed {

using ms = std::chrono::milliseconds;

enum class Part : unsigned char { self, input, plugins, sound, clip };
inline constexpr std::array<std::string_view, 5> part_names{"self", "input", "plugins", "sound", "clip"};
constexpr std::string_view name_of(Part part) { return part_names.at(static_cast<std::size_t>(part)); }

// Writes "fault PART" for the shell when the program is taken down, or when it has been at one thing for too long. Only a program that
// serves the shell sets this up.
class Guard {
    std::optional<timer_t> timer;
    ms limit{};
public:
    Guard() = default;
    ~Guard() { if (timer) ::timer_delete(*timer); }
    Guard(const Guard &) = delete;
    Guard &operator=(const Guard &) = delete;
    void set_up(ms longest);
    // PART is at work from here on. Who was before; leave() gives it back to him.
    Part enter(Part part);
    void leave(Part before);
};

class Loop {
    using clock = std::chrono::steady_clock;
    struct Wait {
        Part part;
        int fd;
        short what;
        std::function<void(short)> then;
        bool gone = false;
    };
    struct Alarm {
        Part part;
        clock::time_point at;
        std::function<void()> then;
        bool gone = false;
    };
    std::vector<std::shared_ptr<Wait>> waits;
    std::vector<std::shared_ptr<Alarm>> alarms;
    std::vector<std::pair<Part, std::string>> faults;
    std::optional<int> code;
    void call(Part part, const std::function<void()> &work);
    void settle_faults();
public:
    // Whoever has this has the callback: when it goes, nobody is called any more. A callback may let go of its own.
    template <class T> class Held {
        std::shared_ptr<T> it;
    public:
        Held() = default;
        explicit Held(std::shared_ptr<T> from) : it(std::move(from)) {}
        Held(Held &&from) noexcept : it(std::move(from.it)) {}
        Held &operator=(Held &&from) noexcept {
            if (this != &from) { reset(); it = std::move(from.it); }
            return *this;
        }
        Held(const Held &) = delete;
        Held &operator=(const Held &) = delete;
        ~Held() { reset(); }
        void reset() noexcept { if (it) it->gone = true; it.reset(); }
        explicit operator bool() const { return it && !it->gone; }
    };
    using Watch = Held<Wait>;
    using Timer = Held<Alarm>;

    Guard guard;
    // Told after the callback is over, so what belongs to that place can go.
    std::function<void(Part, const std::string &)> broke;

    // Every time that FD has one of WHAT, or an end of it closed.
    [[nodiscard]] Watch when(Part part, int fd, short what, std::function<void(short)> then);
    // Once.
    [[nodiscard]] Timer after(Part part, ms time, std::function<void()> then);
    // WORK is PART's, whoever's turn it is: what it throws is PART's fault.
    void as(Part part, const std::function<void()> &work);
    // PART cannot go on.
    void fail(Part part, std::string why) { faults.emplace_back(part, std::move(why)); }
    int run();
    void end(int with) { code = with; }
    void go_on() { code.reset(); }
};

}
