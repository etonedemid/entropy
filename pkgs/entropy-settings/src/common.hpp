// Author: etonedemid
// What every word of entropy-settings needs: its name in complaints, places, and the programs that still do a part.
#pragma once
#include <entropy/files.hpp>
#include <entropy/run.hpp>
#include <entropy/text.hpp>
#include <csignal>
#include <cstdio>
#include <span>

namespace settings {

using namespace entropy;
using Words = std::span<const std::string>;
using std::chrono::milliseconds, std::chrono::seconds, std::chrono::minutes;

inline std::string &called() {      // "entropy-bar": what complaints begin with
    static std::string name = "entropy-settings";
    return name;
}
inline bool put(int to, std::string_view text) { return write_all(to, text, "the output").has_value(); }
// A line on the output. 1 when nobody can hear it.
inline int say(std::string_view text) { return put(1, std::string(text) + "\n") ? 0 : 1; }
inline int complain(std::string_view text, int code = 1) {
    put(2, std::string(text) + "\n");
    return code;
}
inline int fail_as(std::string_view text, int code = 1) { return complain(called() + ": " + std::string(text), code); }

inline std::string home() { return environment("HOME"); }
inline std::string entropy_path() { return environment("ENTROPY_PATH"); }
// $NAME, or HOME and UNDER where it is empty.
inline std::string folder(const char *name, std::string_view under) {
    std::string set = environment(name);
    return set.empty() ? home() + std::string(under) : set;
}
inline std::string config_home() { return folder("XDG_CONFIG_HOME", "/.config"); }
inline std::string state_home() { return folder("XDG_STATE_HOME", "/.local/state"); }
inline std::string runtime_dir(std::string_view otherwise = "/tmp") {
    std::string set = environment("XDG_RUNTIME_DIR");
    return set.empty() ? std::string(otherwise) : set;
}

// A program with our input, output and errors, as a line in a script runs it. Its exit code; 127 when it cannot start,
// 124 when it is over its time: then it goes on without us.
inline int through(std::vector<std::string> words, milliseconds time = minutes(10), std::vector<std::string> more = {}) {
    if (words.empty()) return 127;
    auto around = detail::surroundings(more);
    auto argv = detail::pointers(words), envp = detail::pointers(around);
    pid_t pid = -1;
    if (::posix_spawnp(&pid, words.front().c_str(), nullptr, nullptr, argv.data(), envp.data())) return complain(words.front() + ": cannot start it", 127);
    Child child(pid, false);
    auto code = child.wait(Deadline(time));
    if (code) return *code;
    child.leave();
    return complain(words.front() + " " + code.error().text, 124);
}
// Becomes that program.
inline int become(std::vector<std::string> words) {
    auto argv = detail::pointers(words);
    ::execvp(words.front().c_str(), argv.data());
    return complain(words.front() + ": cannot start it", 127);
}
// run() in our own group: Ctrl-C, or a terminal that goes, ends it with us, as it does with a script.
inline Result<Answer> ask(Command command) {
    command.terminal = true;
    return run(command);
}
// What it prints, without the line ends at its end, as $(...) has it. Its errors go where ours go, and so does what stopped it.
inline Answer capture(std::vector<std::string> words, milliseconds time = seconds(10), bool errors = true, std::size_t limit = 1U << 20U) {
    auto got = ask({.words = std::move(words), .time = time, .answer = true, .complain = errors, .limit = limit});
    if (!got) return {errors ? complain(called() + ": " + got.error().text, 127) : 127, {}};
    while (got->text.ends_with('\n')) got->text.pop_back();
    return std::move(*got);
}
inline std::string translated(std::vector<std::string> words) {
    words.insert(words.begin(), "entropy-i18n");
    return capture(std::move(words)).text;
}
inline int notify(std::vector<std::string> words) {
    words.insert(words.begin(), "entropy-notification-send");
    return through(std::move(words), seconds(30));
}

// Where PATH leads once its links are followed, also to a file that is not there yet: a write goes there and the link stays.
inline std::string end_of(std::string path) {
    for (int hop = 0; hop < 40 && is_link(path); ++hop) {
        std::string to = link_text(path);
        if (to.empty()) break;
        path = to.front() == '/' ? std::move(to) : std::string(folder_of(path)) + "/" + to;
    }
    return path;
}
inline constexpr std::size_t small_file = 4U << 20U;
// While a new file stands beside the old one: who ends us now waits the moment until it has its name, and nothing is left behind.
class Undisturbed {
    sigset_t before{};
public:
    Undisturbed() {
        sigset_t ends;
        ::sigemptyset(&ends);
        for (int s : {SIGTERM, SIGINT, SIGHUP}) ::sigaddset(&ends, s);
        ::sigprocmask(SIG_BLOCK, &ends, &before);
    }
    ~Undisturbed() { ::sigprocmask(SIG_SETMASK, &before, nullptr); }
    Undisturbed(const Undisturbed &) = delete;
    Undisturbed &operator=(const Undisturbed &) = delete;
};
// Whole, beside the file that PATH leads to, which keeps its mode. One that its owner locked stays as it is.
inline Result<> save(const std::string &path, std::string_view text) {
    const std::string target = end_of(path);
    if (exists(target) && ::access(target.c_str(), W_OK)) return fail(path + " may not be written; left as it is");
    const Undisturbed moment;
    return write_file(target, text);
}

// -- the words
int bar(Words);
int bar_text_color(Words);
int dock(Words);
int font_set(Words);
int text_size(Words);
int corners(Words);
int transparency(Words);
int transparency_toggle(Words);
int language(Words);
int weather_status(Words);
int weather_location(Words);
int weather_icon(Words);
int notification_weather(Words);
int notification_time(Words);
int notification_battery(Words);
int battery_low(Words);
int theme_switcher(Words);
int background_switcher(Words);
int theme_remove(Words);
int boot_intro(Words);
int input_method(Words);

std::string location();

}
