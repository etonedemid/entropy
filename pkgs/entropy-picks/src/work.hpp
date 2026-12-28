// A private folder in TMPDIR, gone with its owner.
#pragma once
#include "picks.hpp"
#include <cstdlib>

namespace picks {

class Work {
    std::string at;
public:
    Work() {
        std::string name = or_else("TMPDIR", "/tmp") + "/tmp.XXXXXXXXXX";
        if (::mkdtemp(name.data())) at = std::move(name);
        else note("cannot make a folder in " + or_else("TMPDIR", "/tmp"));
    }
    ~Work() { if (!at.empty()) (void)entropy::remove_tree(at); }
    Work(const Work &) = delete;
    Work &operator=(const Work &) = delete;
    explicit operator bool() const { return !at.empty(); }
    [[nodiscard]] std::string file(std::string_view name) const { return (at + "/").append(name); }
};

// The shell writes DONE when the person has chosen. False when we were told to stop, or after a day.
inline bool until_done(const std::string &done, milliseconds step) {
    const entropy::Deadline deadline{a_day};
    while (!entropy::exists(done)) {
        if (stopped_by || deadline.over()) return false;
        nap(step);
    }
    return true;
}

}
