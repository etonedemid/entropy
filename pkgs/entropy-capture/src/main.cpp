// Author: etonedemid
// Entropy's program for pictures and films of the screen (docs/capture.md). It answers to its own words and to the names of the scripts
// it took over: each of those is a file that names this program as its interpreter, so the first word is then the path of that file.
#include "act.hpp"
#include "clip.hpp"

using namespace entropy;

namespace capture {
namespace {

// A command's name without "entropy-" is ours too. `takes` holds the words that may follow, "*" is any: by a script's name every word is let
// through as the script did, but by ours a wrong one must not begin a film.
struct Name {
    std::string_view word, entropy;
    int (*run)(Texts);
    std::string_view takes = "*";
};
constexpr auto names = std::to_array<Name>({
    {"shot", "capture-screenshot", shot, "smart region windows fullscreen copy save"},
    {"region", "capture-region", region, "smart region windows fullscreen --match-monitor --keep-freeze --take-fullscreen --take-window --select-window next prev left right up down"},
    {"text", "capture-text", text, ""}, {"qr", "capture-qr", qr, ""}, {"color", "", color, "--again"},
    {"record", "capture-screenrecording", record, "--fullscreen --with-desktop-audio --with-microphone-audio --with-webcam --webcam-device= --webcam-size= --resolution= --stop-recording --pause --status --state"},
    {"recorder", "capture-screenrecording-process", recorder},
});
// What it starts of itself.
constexpr auto inner = std::to_array<Name>({{"hold-clipboard", "", hold_clipboard}, {"keep-recording", "", keep_recording}, {"finish-recording", "", finish_recording}});

constexpr std::string_view help = R"(entropy-capture - pictures and films of the screen

  entropy-capture shot [smart|region|windows|fullscreen] [copy|save]
  entropy-capture text                copy the text in a part of the screen
  entropy-capture qr                  copy what a QR code says
  entropy-capture color               copy the color of a pixel
  entropy-capture record [--fullscreen] [--with-desktop-audio] [--with-microphone-audio] [--resolution=WxH]
  entropy-capture record --stop-recording | --pause | --status
  entropy-capture region [region|windows|smart|fullscreen] [--match-monitor] [--keep-freeze]
  entropy-capture --list              every word there is

While picking: drag, or click a window. tab and arrows choose a window, enter takes it, ctrl+enter the whole screen, esc ends it.
)";

bool may_follow(std::string_view takes, std::string_view word) {
    if (takes == "*") return true;
    while (!takes.empty()) {
        const auto end = std::min(takes.find(' '), takes.size());
        const auto one = takes.substr(0, end);
        if (one.ends_with('=') ? word.starts_with(one) : word == one) return true;
        takes.remove_prefix(std::min(end + 1, takes.size()));
    }
    return false;
}
bool asks_for_help(std::string_view word) { return word == "--help" || word == "-h"; }

int main_of(std::span<char *> arguments) {
    std::vector<std::string> words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-capture"; };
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
    const bool by_ours = !a_script(called);
    if (!by_ours) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
    }
    if (asks_for_help(called) || called == "help" || (by_ours && std::ranges::any_of(words, asks_for_help))) { printed = write_all(1, help, "the help").has_value(); return 0; }
    if (called == "--list") {
        for (const auto &name : names) print_line(std::string(name.word));
        return 0;
    }
    for (const auto &all : {std::span<const Name>(names), std::span<const Name>(inner)})
        for (const auto &name : all)
            if (called == name.word || (!name.entropy.empty() && called == name.entropy)) {
                const auto wrong = std::ranges::find_if(words, [&](const auto &word) { return !may_follow(name.takes, word); });
                if (!by_ours || wrong == words.end()) return name.run(words);
                note(called + " does not know \"" + *wrong + "\"; entropy-capture --help says what it takes");
                return 2;
            }
    note("there is no \"" + called + "\"; entropy-capture --list says what there is");
    return 2;
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    try {
        const int code = capture::main_of(std::span(arguments, static_cast<std::size_t>(count)));
        return capture::printed ? code : 1;
    } catch (const std::exception &e) {
        capture::note(e.what());
        return 1;
    }
}
