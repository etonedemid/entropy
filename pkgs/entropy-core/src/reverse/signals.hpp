// Author: etonedemid
// Work that may be stopped, and then says how far it got.
#pragma once
#include <array>
#include <csignal>
#include <span>
#include <utility>

namespace command {

namespace detail {
inline volatile std::sig_atomic_t asked_to_stop = 0;
extern "C" inline void ask_to_stop(int) { asked_to_stop = 1; }
}
// Ctrl-C and a kill, seen between two steps.
inline bool is_stopped() { return detail::asked_to_stop != 0; }
// What has to be put back after that is not stopped again.
inline void go_on() { detail::asked_to_stop = 0; }

// While it lives, NOTED only leave a mark and LEFT_OUT do nothing. The usual answers come back after it.
class Patient {
    std::array<std::pair<int, struct sigaction>, 4> before{};
    std::size_t count = 0;
    void set(int number, void (*handler)(int)) {
        struct sigaction now{};
        now.sa_handler = handler;       // without SA_RESTART: a wait ends
        ::sigemptyset(&now.sa_mask);
        auto &[which, was] = before.at(count);
        which = number;
        if (!::sigaction(number, &now, &was)) ++count;
    }
public:
    explicit Patient(std::initializer_list<int> noted, std::initializer_list<int> left_out = {}) {
        for (int number : noted) set(number, detail::ask_to_stop);
        for (int number : left_out) set(number, SIG_IGN);
    }
    ~Patient() { for (const auto &[which, was] : std::span(before).first(count)) ::sigaction(which, &was, nullptr); }
    Patient(const Patient &) = delete;
    Patient &operator=(const Patient &) = delete;
};

}
