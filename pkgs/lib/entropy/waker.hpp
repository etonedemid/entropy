// Author: etonedemid
// A time limit for calls that have none of their own, as flock() and a write to a terminal that waits.
#pragma once
#include "owned.hpp"
#include <csignal>
#include <ctime>

namespace entropy {

// Wakes this thread out of such a call by a signal whose handler does nothing: at DEADLINE, and again every 5 ms, because the
// first may come just before the call. A program that uses this has no other use for SIGALRM.
class Waker {
    timer_t timer{};
    sigset_t before{};
    bool set = false;
public:
    explicit Waker(const Deadline &deadline) {
        static const bool ready = [] {
            struct sigaction nothing{};
            nothing.sa_handler = [](int) {};
            return ::sigaction(SIGALRM, &nothing, nullptr) == 0;     // without SA_RESTART: the call ends
        }();
        sigset_t alarm;
        ::sigemptyset(&alarm);
        ::sigaddset(&alarm, SIGALRM);
        ::pthread_sigmask(SIG_UNBLOCK, &alarm, &before);
        sigevent event{};
        event.sigev_notify = SIGEV_THREAD_ID;
        event.sigev_signo = SIGALRM;
        event._sigev_un._tid = ::gettid();      // glibc has no other name for it
        if (!ready || ::timer_create(CLOCK_MONOTONIC, &event, &timer)) return;
        set = true;
        long ms = std::max(deadline.left(), 1);
        itimerspec when{{0, 5'000'000}, {ms / 1000, ms % 1000 * 1'000'000}};
        ::timer_settime(timer, 0, &when, nullptr);
    }
    ~Waker() {
        if (set) ::timer_delete(timer);
        ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
    }
    Waker(const Waker &) = delete;
    Waker &operator=(const Waker &) = delete;
    explicit operator bool() const { return set; }
};

}
