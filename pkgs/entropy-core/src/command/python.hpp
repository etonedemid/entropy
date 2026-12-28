// Author: etonedemid
// The way out: the Python modules take over with the words we were given. Nothing is printed before an answer is whole, so this
// can happen anywhere, and the person sees one program. It is thrown: what was started is stopped on the way out.
#pragma once
#include <entropy/files.hpp>
#include <entropy/run.hpp>

namespace command {
using namespace entropy;

inline constexpr std::string_view library = "/usr/lib/entropy";
inline std::vector<std::string> given;                      // the words after "entropy"

inline bool children_ignored = false;                       // who started us did not care for its children; what we become inherits that
inline bool completing = false;                             // for a shell: what is odd is left out, and Python has no part in it

inline Result<> become(const std::string &path, std::vector<std::string> words) {
    auto argv = detail::pointers(words);
    if (children_ignored) std::signal(SIGCHLD, SIG_IGN);
    ::execv(path.c_str(), argv.data());
    return failed(errno, "cannot start", path);
}

struct ToPython {};
[[noreturn]] inline void hand_over() { throw ToPython{}; }

// Only main() calls this, when everything else is gone.
inline int run_python() {
    const std::string python = std::string(library) + "/entropy-py";
    std::vector<std::string> words{python};
    words.insert(words.end(), given.begin(), given.end());
    if (auto done = become(python, std::move(words)); !done) (void)write_all(2, "entropy: " + done.error().text + "\n", "the error");
    return 127;
}

// What there is, or Python looks at it itself.
template <class T> T must(std::optional<T> found) {
    if (!found) hand_over();
    return *std::move(found);
}

}
