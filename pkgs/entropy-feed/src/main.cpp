// Author: etonedemid
// entropy-feed (docs/feed.md). The shell starts it with `serve`. It answers to the names of the scripts it took over as well: each of
// those is a file that names this program as its interpreter, so the first word is then the path of that file.
#include "feed.hpp"
#include <csignal>

using namespace entropy;

namespace feed {
namespace {

struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"serve", [](Words) { return serve(); }}, {"hold", hold}, {"clipboard-paste-text", paste_text}, {"clipboard-paste-file", paste_file}, {"clipboard-open", open_entry},
});

constexpr std::string_view help = R"(entropy-feed - tells the shell what happens to the clipboard, the sound, the input devices and the plugins

  entropy-feed serve                  for the shell, which talks with it (docs/feed.md)
  entropy-feed hold copy|offer        started by that: its input is the clipboard until somebody copies
  entropy-feed WORD [WORDS...]        the same as entropy-WORD
  entropy-feed --list                 every word there is
)";

int main_of(std::span<char *> arguments) {
    std::vector<std::string> words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-feed"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the owner's may call a script by any name: the file that it leads to has ours.
    if (!a_script(called) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        words.erase(words.begin());
    }
    if (a_script(called)) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
    }
    const auto say = [](std::string_view text, int to = STDOUT_FILENO) { return write_all(to, text, "it").has_value(); };
    if (called == "--help" || called == "-h" || called == "help") return say(help) ? 0 : 1;
    if (called == "--list") return std::ranges::all_of(names, [&](const Name &name) { return say(std::string(name.word) + "\n"); }) ? 0 : 1;
    const auto at = std::ranges::find(names, called, &Name::word);
    if (at == names.end()) { say("entropy-feed: there is no \"" + called + "\"; entropy-feed --list says what there is\n", STDERR_FILENO); return 2; }
    return at->run(words);
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our lines with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    try { return feed::main_of(std::span(arguments, static_cast<std::size_t>(count))); }
    catch (const std::exception &e) {
        (void)entropy::write_all(STDERR_FILENO, "entropy-feed: " + std::string(e.what()) + "\n", "it");
        return 1;
    }
}
