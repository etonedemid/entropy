// Author: etonedemid
// What waits in the background of the desktop, in one program: the screens and the lid, drives, notices of crashes, who holds the screen on,
// the input method; and, as a process of its own, the lock before sleep. docs/session.md.
#include "helper.hpp"

namespace entropy::session {
namespace {

constexpr std::string_view usage = R"(entropy-session: the helpers in the background of the desktop
  entropy-session                        all of them; systemd starts it (entropy-session.service)
  entropy-session status                 what does the work of each: this program or a script
  entropy-session old NAME [on|off]      give the work of one to its script, or take it back
  entropy-session NAME                   one of them in front, for a look
NAME is screens, clamshell, modeless, lid, drives, crashes, sleep, saver or input.
)";

const Name *by_word(std::string_view word) {
    auto found = std::ranges::find(names, word, &Name::word);
    return found == names.end() ? nullptr : std::to_address(found);
}
int say(const std::string &text) { return write_all(STDOUT_FILENO, text, "the answer") ? 0 : 1; }

int status_of_all() {
    std::string out, folder = runtime() + "/entropy/session/";
    for (const Name &n : names)
        out += std::string(n.word) + std::string(12 - n.word.size(), ' ') + (old_wanted(n.word) ? "a script" : exists(folder + std::string(n.word) + ".script") ? "a script, because the program failed (journalctl --user -u entropy-session)" : "this program") + "\n";
    return say(out);
}
int choose(const Name &name, std::string_view what) {
    std::string file = old_switch(name.word);
    if (what == "on") {
        if (auto made = make_folders(std::string(folder_of(file))); !made) return log(made.error().text), 1;
        if (auto done = write_file(file, ""); !done) return log(done.error().text), 1;
    } else if (what == "off") {
        if (::unlink(file.c_str()) && errno != ENOENT) return log("cannot delete " + file), 1;
    } else return say(std::string(name.word) + ": " + (old_wanted(name.word) ? "a script" : "this program") + "\n");
    bool shell = name.word == "saver" || name.word == "input";
    std::string unit = name.word == "sleep" ? "entropy-sleep-lock.service" : "entropy-session.service";
    auto done = run({.words = {"systemctl", "--user", "try-restart", unit}, .time = ms(30000), .complain = true});
    return say(std::string(name.word) + ": " + (old_wanted(name.word) ? "a script" : "this program") + " from now on" + (done && done->code == 0 ? "" : ", when " + unit + " starts again") + "\n" +
               (shell && what == "off" ? "The shell comes back to it within a minute.\n" : ""));
}

int by_name(const Name &name) {
    if (old_wanted(name.word)) {
        if (name.word == "sleep") return sleep_by_script();
        auto command = old_command(name);
        auto argv = detail::pointers(command);
        ::execv(argv.front(), argv.data());
        return log("cannot start " + command.back()), 127;
    }
    if (name.word == "clamshell") return do_clamshell();
    if (name.word == "modeless") return do_modeless();
    if (name.word == "lid") return do_lid();
    if (name.word == "sleep") return sleep_monitor();
    return in_front(name.word);
}

int main_of(const std::vector<std::string> &all) {
    std::span<const std::string> words(all);
    if (words.empty()) return serve();
    // Called as the interpreter of a script: its path comes first.
    if (words.front().contains('/')) {
        std::string_view script = base_name(words.front());
        auto found = std::ranges::find(names, script, &Name::script);
        if (found != names.end()) return by_name(*found);
    }
    const std::string &first = words.front();
    if (first == "do" && words.size() > 1) {
        const std::string &what = words[1];
        auto rest = words.subspan(2);
        if (what == "screens") return do_screens(rest);
        if (what == "drives") return do_drives(rest);
        if (what == "crash") return do_crash(rest);
        if (what == "shell") return do_shell();
    }
    if (first == "status" && words.size() == 1) return status_of_all();
    if (first == "old" && (words.size() == 2 || (words.size() == 3 && (words[2] == "on" || words[2] == "off"))))
        if (const Name *name = by_word(words[1])) return choose(*name, words.size() == 3 ? words[2] : "");
    if (const Name *name = by_word(first); name && words.size() == 1) return by_name(*name);
    bool help = first == "-h" || first == "--help" || first == "help";
    (void)write_all(help ? STDOUT_FILENO : STDERR_FILENO, usage, "the answer");
    return help ? 0 : 2;
}

}
}

int main(int argc, char **argv) {
    try {
        std::span<char *> given(argv, static_cast<std::size_t>(argc));
        return entropy::session::main_of(std::vector<std::string>(given.begin() + (argc ? 1 : 0), given.end()));
    } catch (const std::exception &error) {
        entropy::session::log(error.what());
        return 1;
    }
}
