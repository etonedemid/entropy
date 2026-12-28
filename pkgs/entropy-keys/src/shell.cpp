// Author: etonedemid
// entropy-shell: a call into the running shell, over its own socket. Fields between unit separators, a record separator at the end; it
// answers "OK", a unit separator and what the call returned, or "SKIP" when it has no such call. Whoever does not get through goes to
// the script, which asks Quickshell's own way (45 ms) and knows what to say when there is no shell at all.
#include "json.hpp"
#include "keys.hpp"
#include "pass.hpp"
#include <entropy/md5.hpp>
#include <entropy/socket.hpp>

using namespace entropy;

namespace keys {
namespace {

using List = std::vector<std::string>;

constexpr std::string_view usage = R"(Usage: entropy-shell [-q] <target> <method> [args...]

Forwards an IPC call to the running Entropy shell. The shell is expected
to already be running; this command does not start it.

Options:
  -q  Quiet best-effort mode. Suppress output and return success even when
      the shell, target, method, or arguments are unavailable.

Examples:
  entropy-shell shell ping
  entropy-shell -q entropy.indicators refresh
  entropy-shell shell listPlugins
  entropy-shell shell toggle entropy.menu '{"menu":"root"}'
)";

// Who calls from outside the session (ssh, a console) has no display, or that of one that is gone: the newest there is.
bool find_display() {
    std::string display = environment("WAYLAND_DISPLAY"), folder = session_folder();
    if (!display.empty() && exists(display.starts_with('/') ? display : folder + "/" + display)) return true;
    std::string newest;
    timespec time{};
    for (const auto &entry : entries(folder)) {
        std::string_view name = entry.name;
        if (!name.starts_with("wayland-") || name.size() < 9 || !is_digit(name[8]) || name.ends_with(".lock")) continue;
        auto is = status(folder + "/" + entry.name);
        if (!is) continue;
        if (newest.empty() || std::pair(is->st_mtim.tv_sec, is->st_mtim.tv_nsec) > std::pair(time.tv_sec, time.tv_nsec)) newest = name, time = is->st_mtim;
    }
    if (!newest.empty()) ::setenv("WAYLAND_DISPLAY", newest.c_str(), 1);
    return !newest.empty() || !display.empty();
}

// "2s" as `timeout` reads it; 0 is no limit. Nothing for what is no time.
std::optional<std::chrono::milliseconds> patience() {
    std::string text = environment("ENTROPY_SHELL_IPC_TIMEOUT");
    if (text.empty()) return std::chrono::seconds(2);
    double unit = 1;
    if (text.ends_with('m')) unit = 60;
    else if (text.ends_with('h')) unit = 3600;
    else if (text.ends_with('d')) unit = 86400;
    if (!is_digit(text.back()) && (text.ends_with('s') || unit > 1)) text.pop_back();
    auto value = is_digit(text.empty() ? ' ' : text.front()) ? number<double>(text) : std::nullopt;
    if (!value) return std::nullopt;
    double seconds = *value * unit;
    return seconds > 0 && seconds < 86400 ? std::chrono::milliseconds(static_cast<long>(seconds * 1000) + 1) : std::chrono::hours(24);
}

enum class How : unsigned char { answered, unanswered, nobody };
struct Line {
    How how = How::nobody;
    Fd fd{};
};
// The request is out, or it never went.
Line call(const List &words, const Deadline &deadline) {
    std::string request;
    for (const auto &word : words) {
        if (word.find_first_of("\x1e\x1f") != std::string::npos) return {};
        if (!request.empty()) request += '\x1f';
        request += word;
    }
    std::string socket = session_folder() + "/entropy-shell-" + md5(desktop_folder() + "/shell\n" + environment("WAYLAND_DISPLAY")).substr(0, 16) + ".sock";
    if (auto is = status(socket); !is || !S_ISSOCK(is->st_mode)) return {};
    auto fd = connect_unix(socket, deadline);
    if (!fd) return {.how = deadline.over() ? How::unanswered : How::nobody};
    if (!say(*fd, request += '\x1e', deadline)) return {.how = How::unanswered};
    return {.how = How::answered, .fd = std::move(*fd)};
}
// What came back. A call that went out and got no answer may have run: it is not made twice.
struct Heard {
    How how;
    std::string text{};
};
Heard hear(const Line &line, const Deadline &deadline) {
    if (line.how != How::answered) return {.how = line.how};
    auto heard = listen_to(line.fd, deadline, '\x1e', usual_limit);
    if (!heard || !heard->ends_with('\x1e')) return {.how = How::unanswered};
    if (heard->starts_with("SKIP")) return {.how = How::nobody};
    if (!heard->starts_with("OK\x1f")) return {.how = How::unanswered};
    return {.how = How::answered, .text = heard->substr(3, heard->size() - 4)};
}
List completed(List words) {
    if (words.size() == 3 && words[0] == "shell" && (words[1] == "summon" || words[1] == "toggle")) words.emplace_back("{}");
    return words;
}
bool usable() { return !desktop_folder().empty() && is_file(desktop_folder() + "/shell/shell.qml") && find_display(); }

}

int shell(Words words) {
    bool quiet = !words.empty() && words.front() == "-q";
    const Words all = words;
    if (quiet) words = words.subspan(1);
    auto fail = [&](std::string_view why) {
        if (!quiet) note(why);
        return quiet ? 0 : 1;
    };
    if (words.empty() || words.front() == "-h" || words.front() == "--help") { print(usage); return 0; }
    if (words.size() < 2) return fail("Usage: entropy-shell <target> <method> [args...]");
    if (desktop_folder().empty()) return fail("ENTROPY_PATH is not set");
    if (std::string file = desktop_folder() + "/shell/shell.qml"; !is_file(file)) return fail("entropy-shell config not found: " + file);
    if (!find_display()) return fail("entropy-shell is not running");
    auto time = patience();
    if (!time) return become_script("shell", all);
    Deadline deadline(*time);
    auto [how, text] = hear(call(completed(List(words.begin(), words.end())), deadline), deadline);
    if (how == How::nobody) return become_script("shell", all);
    if (how == How::unanswered) return fail("entropy-shell is not responding");
    std::erase(text, '\0');     // as Bash's $(...), which keeps no zero bytes and no line ends
    while (text.ends_with('\n')) text.pop_back();
    if (!quiet && !text.empty()) print_line(text);
    return 0;
}

void tell_shell(const List &words, Fd *held) {
    if (!usable()) return;
    auto time = patience();
    Deadline deadline(time.value_or(std::chrono::seconds(2)));
    const Line line = call(completed(words), deadline);
    if (held) held->reset();
    if (hear(line, deadline).how == How::nobody) (void)pass_script("shell", with({"-q"}, words));
}

void tell_shell_behind(const List &words) {
    if (!usable()) return;
    Deadline deadline(std::chrono::seconds(2));
    Line line = call(completed(words), deadline);
    // The socket stays open until the shell has answered: closed before, it might take the request with it.
    behind([&] {
        if (hear(line, deadline).how == How::nobody) (void)pass_script("shell", with({"-q"}, words));
    });
}

void show(const Shown &what, Fd *held) {
    std::string progress;
    if (!what.progress.empty()) progress = local_number(what.progress) + "%";
    std::string wish = "{";
    auto put = [&](std::string_view name, std::string_view value) { ((((wish += wish.size() > 1 ? "," : "") += json_text(name)) += ':') += json_text(value)); };
    put("icon", what.icon), put("message", what.message), put("value", what.progress), put("progressText", progress);
    put("max", "100"), put("duration", what.duration), put("audioSink", what.audio_sink);
    tell_shell({"osd", "show", wish += '}'}, held);
}

int osd(Words words) {
    Shown what;
    for (; !words.empty(); words = words.subspan(2)) {
        const std::string &option = words.front();
        std::string *place = option == "-i" || option == "--icon" ? &what.icon : option == "-m" || option == "--message" ? &what.message
            : option == "-p" || option == "--progress" ? &what.progress : option == "-d" || option == "--duration" ? &what.duration
            : option == "--audio-sink" ? &what.audio_sink : nullptr;
        if (option == "-h" || option == "--help") return become({"entropy", "osd", "--help"});
        if (!place) { note("Unknown OSD option: " + option); return 1; }
        if (words.size() < 2) { note("entropy-osd: " + option + " needs a value"); return 1; }
        *place = words[1];
    }
    show(what);
    return 0;
}

int dismiss_notice(Words words) {
    if (words.empty()) { print_line("Usage: entropy-notification-dismiss <summary>"); return 1; }
    tell_shell({"notifications", "dismiss", words.front()});
    return 0;
}

int menu(Words words) {
    std::string verb = words.empty() ? "toggle" : words[0], route = words.size() < 2 ? "root" : words[1];
    List call;
    if (verb == "toggle" || verb == "summon") call = {"shell", verb, "entropy.menu", "{\"menu\":" + json_text(route) + "}"};
    else if (verb == "close") call = {"shell", "hide", "entropy.menu"};
    else if (verb == "refresh" || verb == "ping") call = {"shell", "call", "entropy.menu", verb, "{}"};
    else return become_script("menu", words);
    return shell(call);
}

int switch_media_source(Words words) {
    std::string to = words.empty() || words.front().empty() ? "next" : words.front();
    if (to != "next" && to != "previous") { note("Usage: entropy-audio-source-switch [next|previous]"); return 1; }
    return shell(List{"media", to == "next" ? "sourceSwitch" : "sourceSwitchPrevious"});
}

}
