// Author: etonedemid
#include "helper.hpp"

namespace entropy::session {

std::string home() {
    std::string out = environment("HOME");
    return out.empty() ? "/" : out;
}
std::string runtime() {
    std::string out = environment("XDG_RUNTIME_DIR");
    return out.empty() ? "/run/user/" + std::to_string(::getuid()) : out;
}
std::string state_folder() {
    std::string out = runtime() + "/entropy/session";
    if (auto made = make_folders(out); !made) log(made.error().text);
    return out;
}
std::string state_home() { return home() + "/.local/state/entropy"; }

std::string old_switch(std::string_view word) {
    std::string at = environment("XDG_CONFIG_HOME");
    return (at.empty() ? home() + "/.config" : at) + "/entropy/session/old/" + std::string(word);
}
bool old_wanted(std::string_view word) { return exists(old_switch(word)) || exists("/etc/entropy/session/old/" + std::string(word)); }

std::vector<std::string> old_command(const Name &name) {
    std::string script = std::string(scripts) + std::string(name.script);
    if (name.script.ends_with(".py")) return {"/usr/bin/python3", script};
    return {script};
}

void log(const std::string &text) { (void)write_all(STDERR_FILENO, "entropy-session: " + text + "\n", "the journal"); }

int seconds_from(const char *variable, int usual, int least) {
    auto got = number<int>(environment(variable));
    return got && *got >= least && *got <= 86400 ? *got : usual;
}

Command chore(std::vector<std::string> words, ms time) {
    Command out{.words = {"/proc/self/exe", "do"}, .time = time, .answer = true, .complain = true};
    out.words.insert(out.words.end(), words.begin(), words.end());
    return out;
}

void Job::start(Loop &loop, Place &place, Command command, std::function<void(int, std::string)> what) {
    stop();
    said.clear();
    then = std::move(what);
    command.answer = true;
    auto made = entropy::start(command);
    if (!made) {
        log(made.error().text);
        out = loop.after(place, ms(0), [this] { over(true); });
        return;
    }
    child.emplace(std::move(*made));
    if (command.time > ms(0)) late = loop.after(place, command.time, [this] { over(true); });
    out = loop.when(place, child->out.get(), EPOLLIN, [this, limit = command.limit](std::uint32_t) {
        std::array<char, 1U << 12U> buffer;
        ssize_t got = ::read(child->out.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) return;
        if (got <= 0) return over(false);
        if (limit) said.append(buffer.data(), static_cast<std::size_t>(got));      // 0: nobody wants to know
        if (said.size() > limit) over(true);
    });
}

void Job::over(bool too_late) {
    int code = -1;
    // Its output has ended, and with it the program, but for a moment.
    if (!too_late && child) code = child->wait(Deadline(ms(1000))).value_or(-1);
    std::string text = std::exchange(said, {});
    auto what = std::exchange(then, nullptr);
    stop();
    if (what) what(code, std::move(text));
}

void Helper::enter() noexcept { service.enter(*this); }
void Helper::leave() noexcept { service.leave(); }
void Helper::broke(const char *why) noexcept {
    try { service.broke(*this, why); }
    catch (...) { std::abort(); }       // no memory for one sentence: a new start is better
}

Result<> Service::need(bool system_bus) {
    Bus &bus = system_bus ? system : session;
    if (bus) return {};
    auto made = Bus::open(system_bus);
    if (!made) return std::unexpected(std::move(made.error()));
    if (auto joined = made->join(loop); !joined) return joined;
    bus = std::move(*made);
    return {};
}

}
