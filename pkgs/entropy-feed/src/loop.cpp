// Author: etonedemid
#include "loop.hpp"
#include <algorithm>
#include <cerrno>
#include <ctime>

namespace feed {
namespace {

volatile std::sig_atomic_t at_work = 0;     // the place whose callback runs

constexpr std::array<std::string_view, 5> last_words{"\nfault self\n", "\nfault input\n", "\nfault plugins\n", "\nfault sound\n", "\nfault clip\n"};

// Runs while anything may be broken: one write, and the end as it would have come.
void taken_down(int signal) {
    const auto which = static_cast<std::size_t>(at_work);
    const std::string_view words = which < last_words.size() ? last_words[which] : last_words[0];
    (void)!::write(STDOUT_FILENO, words.data(), words.size());
    const int how = signal >= SIGRTMIN ? SIGABRT : signal;
    std::signal(how, SIG_DFL);
    ::raise(how);
}

alignas(16) std::array<std::byte, 65536> spare_stack;     // for the end of a stack that is full

}

void Guard::set_up(ms longest) {
    limit = longest;
    stack_t spare{};
    spare.ss_sp = spare_stack.data();
    spare.ss_size = spare_stack.size();
    ::sigaltstack(&spare, nullptr);
    struct sigaction act{};
    act.sa_handler = taken_down;
    act.sa_flags = SA_ONSTACK | SA_NODEFER;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS, SIGRTMIN}) ::sigaction(s, &act, nullptr);
    sigevent event{};
    event.sigev_notify = SIGEV_SIGNAL;
    event.sigev_signo = SIGRTMIN;
    timer_t made{};
    if (!::timer_create(CLOCK_MONOTONIC, &event, &made)) timer = made;
}

Part Guard::enter(Part part) {
    const std::sig_atomic_t was = at_work;
    const auto before = static_cast<Part>(was);
    at_work = static_cast<std::sig_atomic_t>(part);
    if (!timer) return before;
    const itimerspec when{{0, 0}, {limit.count() / 1000, limit.count() % 1000 * 1'000'000}};
    ::timer_settime(*timer, 0, &when, nullptr);
    return before;
}

void Guard::leave(Part before) {
    at_work = static_cast<std::sig_atomic_t>(before);
    if (!timer || before != Part::self) return;
    const itimerspec never{};
    ::timer_settime(*timer, 0, &never, nullptr);
}

void Loop::as(Part part, const std::function<void()> &work) {
    const Part before = guard.enter(part);
    try { work(); }
    catch (const std::exception &error) { fail(part, error.what()); }
    catch (...) { fail(part, "it threw something"); }
    guard.leave(before);
}

void Loop::call(Part part, const std::function<void()> &work) {
    as(part, work);
    settle_faults();
}

void Loop::settle_faults() {
    // Who hears of one may cause another: those wait for their turn.
    for (auto now = std::exchange(faults, {}); !now.empty(); now = std::exchange(faults, {}))
        for (const auto &[part, why] : now)
            if (broke) broke(part, why);
}

Loop::Watch Loop::when(Part part, int fd, short what, std::function<void(short)> then) {
    waits.push_back(std::make_shared<Wait>(Wait{part, fd, what, std::move(then)}));
    return Watch(waits.back());
}

Loop::Timer Loop::after(Part part, ms time, std::function<void()> then) {
    alarms.push_back(std::make_shared<Alarm>(Alarm{part, clock::now() + time, std::move(then)}));
    return Timer(alarms.back());
}

int Loop::run() {
    settle_faults();
    std::vector<pollfd> ends;
    while (!code) {
        std::erase_if(waits, [](const auto &w) { return w->gone; });
        std::erase_if(alarms, [](const auto &a) { return a->gone; });
        const auto asked = waits;       // callbacks add and take away while we go through them
        ends.clear();
        for (const auto &w : asked) ends.push_back({w->fd, w->what, 0});
        int time = -1;
        if (!alarms.empty()) {
            const auto next = (*std::ranges::min_element(alarms, {}, [](const auto &a) { return a->at; }))->at;
            time = entropy::Deadline(std::chrono::ceil<ms>(next - clock::now())).left();
        }
        const int n = ::poll(ends.data(), ends.size(), time);
        if (n < 0 && errno != EINTR) return 1;
        const auto now = clock::now();
        for (const auto &a : std::vector(alarms)) {
            if (a->gone || a->at > now) continue;
            a->gone = true;
            call(a->part, a->then);
            if (code) return *code;
        }
        if (n <= 0) continue;
        for (std::size_t i = 0; i < asked.size(); ++i) {
            const auto &w = asked.at(i);
            if (const short got = ends.at(i).revents; got && !w->gone) call(w->part, [&] { w->then(got); });
            if (code) return *code;
        }
    }
    return *code;
}

}
