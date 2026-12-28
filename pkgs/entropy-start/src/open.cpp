// Author: etonedemid
// The editor, a terminal for one command and its last line, and an app that is started anew.
#include "pass.hpp"
#include "pattern.hpp"
#include "program.hpp"
#include "start.hpp"
#include <termios.h>

using namespace entropy;

namespace start {
namespace {

bool in_terminal(std::string_view editor) {
    for (std::string_view one : {"nvim", "vim", "vi", "nano", "micro", "hx", "helix", "fresh"})
        if (editor == one) return true;
    return false;
}

// The colors of gum's questions, as the theme has them now. What we were started with is from the login.
void gum_colors() {
    const std::string text = text_of(in_home(".local/state/entropy/current/theme/gum_env.lua"), text_limit);
    for (std::string_view line : lines(text)) {
        constexpr std::string_view call = "hl.env(\"";
        const std::size_t at = line.find(call);
        if (at == std::string_view::npos) continue;
        line.remove_prefix(at + call.size());
        const std::size_t end = line.find('"');
        if (end == std::string_view::npos || end == 0 || !line.substr(end).starts_with("\", \"")) continue;
        const std::string name(line.substr(0, end));
        line.remove_prefix(end + 4);
        const std::size_t last = line.find("\")");
        if (last == std::string_view::npos || last == 0 || line.substr(0, last).contains('"')) continue;
        if (std::ranges::all_of(name, [](char c) { return is_upper(c) || is_digit(c) || c == '_'; })) ::setenv(name.c_str(), std::string(line.substr(0, last)).c_str(), 1);
    }
}

// The terminal without echo, one key at a time, and as it was when this goes.
class Keys {
    Fd terminal;
    termios before{};
    bool changed = false;
public:
    Keys() : terminal(open_raw(AT_FDCWD, "/dev/tty", O_RDWR | O_NOCTTY)) {
        if (!terminal || ::tcgetattr(terminal.get(), &before)) return;
        termios now = before;
        now.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);
        now.c_cc[VMIN] = 1, now.c_cc[VTIME] = 0;
        changed = !::tcsetattr(terminal.get(), TCSADRAIN, &now);
    }
    ~Keys() { if (changed) (void)::tcsetattr(terminal.get(), TCSADRAIN, &before); }
    Keys(const Keys &) = delete;
    Keys &operator=(const Keys &) = delete;
    explicit operator bool() const { return static_cast<bool>(terminal); }
    [[nodiscard]] int get() const { return terminal.get(); }
    void say(std::string_view text) const { (void)write_all(terminal, text, "the terminal"); }
    // Takes what lies there. False when there is nobody at the other end any more.
    [[nodiscard]] bool take() const {
        std::array<char, 256> some;
        ssize_t n;
        do n = ::read(terminal.get(), some.data(), some.size()); while (n < 0 && errno == EINTR);
        return n > 0;
    }
};

}

int editor(Words words) {
    // --inline waits for the editor; --terminal also keeps it in the terminal we are in, so a window editor gives way to vi.
    bool wait = false, here = false;
    if (!words.empty() && (words.front() == "--inline" || words.front() == "--terminal")) {
        wait = true, here = words.front() == "--terminal";
        words = words.subspan(1);
    }
    std::string editor;
    const std::string choice = in_home(".local/state/entropy/defaults/editor");
    if (is_file(choice)) {
        const std::string text = text_of(choice, text_limit);
        editor = trim(first_line(text));
    }
    if (editor == "sublime_text") editor = "subl";      // its package calls the program that
    // Without a choice: VS Code in a window, nano where a program waits for the text (git commit, sudoedit).
    if (editor.empty() || program(editor).empty()) editor = wait ? "nano" : "code";
    // A window editor opens neither in a terminal nor in a session without a display.
    if ((here || environment("WAYLAND_DISPLAY").empty()) && !in_terminal(base_name(editor))) editor = "vi";

    const std::string name(base_name(editor));
    if (in_terminal(name)) return become(with(wait ? List{editor, "--"} : List{"entropy-launch-tui", editor, "--"}, words));
    if (name == "code") return wait ? become(with({"code", "--wait", "--"}, words)) : become_apart(with({"uwsm-app", "--", "code", "--"}, words));
    return become_apart(with({"uwsm-app", "--", editor, "--"}, words));
}

int presentation(Words words) {
    gum_colors();
    std::string command;
    for (const auto &word : words) (command += command.empty() && &word == words.data() ? "" : " ") += word;
    // The window is named after what runs in it: "update", "pkg install".
    std::string title = command.substr(0, command.find_first_of(";&|'\""));
    title.resize(std::min(title.find(" -"), title.size()));
    for (std::string_view front : {"entropy-", "entropy "})
        if (title.starts_with(front)) title.erase(0, front.size());
    std::ranges::replace(title, '-', ' ');
    std::string_view rest = title;
    for (int i = 0; i < 40 && !rest.empty(); ++i)
        if (!next_letter(rest)) rest.remove_prefix(1);
    title.resize(title.size() - rest.size());
    // The command is the caller's own line for a shell. Who stopped it with Ctrl+C has seen how it ended.
    return become_apart({"uwsm-app", "-p", "OOMPolicy=continue", "--", "xdg-terminal-exec", "--app-id=org.entropy.terminal", "--title=" + title, "-e", "bash", "-c",
        command + "; code=$?; if (( code != 130 )); then entropy-show-done $code; fi"});
}

int show_done(Words words) {
    const std::string code = words.empty() || words.front().empty() ? "0" : words.front();
    // Ctrl+C and a closed window come as something to read, so that the terminal gets its echo back first.
    const Signals signals{SIGINT, SIGTERM, SIGHUP, SIGQUIT};
    int stopped = 0;
    {
        const Keys keys;
        if (!keys) return 0;
        auto key = [&](const Deadline &deadline) {
            std::array<pollfd, 2> ends{pollfd{keys.get(), POLLIN, 0}, pollfd{signals.get(), POLLIN, 0}};
            int n;
            do n = ::poll(ends.data(), ends.size(), deadline.left()); while (n < 0 && errno == EINTR);
            if (n > 0 && ends[1].revents) {
                signalfd_siginfo which{};
                stopped = ::read(signals.get(), &which, sizeof which) == sizeof which ? static_cast<int>(which.ssi_signo) : SIGTERM;
            }
            return n > 0 && ends[0].revents && !stopped;
        };
        // What the command left unread, or was typed while it ran, is no answer.
        const Deadline enough(std::chrono::seconds(3));
        while (!enough.over() && key(Deadline(ms(100))) && keys.take()) {}
        if (!stopped) {
            if (number<int>(code).value_or(0)) keys.say("\n[\033[91mFAILED\033[0m] it ended with " + code + "\n");
            keys.say("\n\033[97m> press any key\033[0m ");
            const Deadline day(std::chrono::hours(24 * 20));
            if (key(day)) (void)keys.take();
            keys.say("\n");
        }
    }
    if (stopped) {
        std::signal(stopped, SIG_DFL);
        sigset_t all;
        ::sigfillset(&all);
        ::pthread_sigmask(SIG_UNBLOCK, &all, nullptr);
        (void)::raise(stopped);
    }
    return 0;
}

int restart_app(Words words) {
    if (words.empty() || words.front().empty()) { note("Usage: entropy-restart-app <application-name> [application-args...]"); return 1; }
    const std::string &name = words.front();
    // A name is a pattern to pkill. Most are only a name; the others are its to read.
    if (!std::ranges::all_of(name, [](char c) { return is_word(c) || c == '-' || c == '+' || c == ' '; }) || name.contains('+')) return become_script("restart-app", words);
    std::vector<Program> old;
    for (pid_t one : processes([&](const std::string &folder) { return trim(std::string_view(text_of(folder + "/comm", 256))) == name; }))
        if (Program program(one, false); program.send(SIGTERM)) old.push_back(std::move(program));
    // An app that lets only one of itself run would find the old one still there, hand over to it and be gone with it.
    behind([&] {
        (void)all_ended(old, Deadline(std::chrono::seconds(5)));
        (void)start_apart(with({"uwsm-app", "--"}, words));
    });
    return 0;
}

}
