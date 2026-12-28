// Author: etonedemid
// The compositor's start, between uwsm and the desktop's first picture. uwsm begins as a new Python for each of its steps, 65 ms every
// time; these two do what its `aux exec` and `aux waitenv` do. Whatever is not as usual goes to uwsm itself.
#include "bus.hpp"
#include "pass.hpp"
#include "quoted.hpp"
#include "start.hpp"
#include <map>
#include <set>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>

using namespace entropy;
using namespace std::chrono_literals;

namespace start {
namespace {

using Names = std::set<std::string, std::less<>>;
using Around = std::map<std::string, std::string, std::less<>>;
const std::string systemd = "org.freedesktop.systemd1", systemd_path = "/org/freedesktop/systemd1";
constexpr auto step = 50ms;
// systemd and Python let a service live when somebody hangs up on it; a compositor has to go on with that.
void (*const deaf)(int) = SIG_IGN;

// "<3>": an error, for the journal.
void complain(const std::string &what) { note("<3>" + what); }

// As uwsm sees it: a name that a shell can have, and not one of a shell's own.
bool counts(std::string_view name) {
    constexpr auto own = std::to_array<std::string_view>({"_", "SHELL", "PWD", "OLDWD"});
    return !name.empty() && !is_digit(name.front()) && std::ranges::all_of(name, is_word) && std::ranges::find(own, name) == own.end();
}

// What systemd gives to everything it starts from here on.
Result<Around> around(Bus &bus) {
    Packer body;
    body.text(systemd + ".Manager"), body.text("Environment");
    auto said = bus.call({.to = systemd, .path = systemd_path, .interface = "org.freedesktop.DBus.Properties", .member = "Get", .signature = "ss", .body = body.all()}, Deadline(2s));
    if (!said) return std::unexpected(std::move(said.error()));
    Unpacker in(said->body);
    if (in.signature() != "as" || !in.number()) return fail("systemd's variables are not a list");
    Around out;
    while (in.more()) {
        const auto one = in.text();
        if (!one) return fail("systemd's variables cannot be read");
        if (const auto name = one->substr(0, one->find('=')); name.size() < one->size() && counts(name)) out[std::string(name)] = one->substr(name.size() + 1);
    }
    return out;
}

Result<std::string> about(Bus &bus, const std::string &unit, const std::string &kind, const std::string &name) {
    Packer body;
    body.text(unit);
    auto said = bus.call({.to = systemd, .path = systemd_path, .interface = systemd + ".Manager", .member = "GetUnit", .signature = "s", .body = body.all()}, Deadline(2s));
    if (!said) return std::unexpected(std::move(said.error()));
    Unpacker in(said->body);
    const auto path = in.text();
    return path ? property(bus, systemd, std::string(*path), systemd + "." + kind, name, Deadline(2s)) : fail("systemd does not say where " + unit + " is");
}

// How long UNIT may take to start, or what the owner says, or half a minute.
std::chrono::seconds time_of(Bus &bus, const std::string &unit) {
    if (const auto us = about(bus, unit, "Service", "TimeoutStartUSec"))
        if (const auto n = number<std::uint64_t>(*us)) return std::chrono::seconds(std::min<std::uint64_t>(*n / 1'000'000, 86'400));
    const auto said = number<unsigned>(environment("UWSM_WAIT_VARNAMES_TIMEOUT"));
    return std::chrono::seconds(said && *said ? *said : 30);
}

// Until the compositor's variables are there for everybody, and a moment longer for those that come with them.
Result<> wait_for_display(Bus &bus, std::chrono::seconds time) {
    Names missing{"WAYLAND_DISPLAY"};
    const std::string more = environment("UWSM_WAIT_VARNAMES", 1U << 16U);
    for (const auto name : entropy::words(more)) if (counts(name)) missing.emplace(name);
    for (const Deadline end(time);;) {
        const auto now = around(bus);
        if (!now) return std::unexpected(now.error());
        std::erase_if(missing, [&](const std::string &name) { return now->contains(name); });
        if (missing.empty()) break;
        if (end.over()) {
            std::string names;
            for (const auto &name : missing) names += " " + name;
            return fail("these variables did not come:" + names);
        }
        std::this_thread::sleep_for(step);
    }
    // Digits and one point, whatever the language writes there.
    const std::string settle = or_else("UWSM_WAIT_VARNAMES_SETTLETIME", "0.2");
    double seconds = 0.2;
    if (const auto [at, wrong] = std::from_chars(settle.data(), std::to_address(settle.end()), seconds); wrong != std::errc() || at != std::to_address(settle.end()) || !(seconds >= 0 && seconds < 60)) seconds = 0.2;
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    return {};
}

// A set of uwsm's as the owner changed it: "NAME" and "+NAME" are added, then "-NAME" goes.
Names changed(Names names, const char *variable) {
    const std::string text = environment(variable, 1U << 16U);
    const auto all = entropy::words(text);
    for (std::string_view word : all) {
        if (word.starts_with('+')) word.remove_prefix(1);
        if (counts(word)) names.emplace(word);
    }
    for (const std::string_view word : all) if (word.starts_with('-')) names.erase(std::string(word.substr(1)));
    return names;
}

// The list of what `uwsm aux cleanup-env` takes out of systemd again when the session ends.
void clean_up_later(const Around &came) {
    const Names always = changed({"DISPLAY", "LANG", "PATH", "WAYLAND_DISPLAY", "XCURSOR_SIZE", "XCURSOR_THEME", "XDG_CURRENT_DESKTOP", "XDG_MENU_PREFIX", "XDG_SESSION_DESKTOP", "XDG_SESSION_CLASS",
                                  "XDG_SESSION_TYPE", "NOTIFY_SOCKET", "XDG_SEAT", "XDG_SEAT_PATH", "XDG_SESSION_ID", "XDG_SESSION_PATH", "XDG_VTNR"}, "UWSM_ALWAYS_CLEANUP_VARNAMES");
    const Names never = changed({"SSH_AGENT_LAUNCHER", "SSH_AUTH_SOCK", "SSH_AGENT_PID"}, "UWSM_NEVER_CLEANUP_VARNAMES");
    const std::string folder = session_folder() + "/uwsm", file = folder + "/env_cleanup.list";
    const std::string text = text_of(file, text_limit);
    std::string added;
    Names had;
    for (const auto line : lines(text)) had.emplace(trim(line));
    for (const auto &[name, value] : came)
        if (!always.contains(name) && !never.contains(name) && !had.contains(name)) added += name + "\n";
    if (added.empty()) return;
    std::string shown = "\n" + added.substr(0, added.size() - 1);
    replace_all(shown, "\n", "\n  ");
    print_line("Marking variables for later cleanup from systemd user manager on stop:" + shown);
    // At its end and in one go: `uwsm finalize`, where the owner's settings call it, adds to it at the same time.
    const bool there = make_folders(folder).has_value();
    const Fd list(there ? open_raw(AT_FDCWD, file, O_WRONLY | O_APPEND | O_CREAT) : -1);
    if (!list || !write_all(list, added, file)) complain("cannot write " + file);
}

bool tell_systemd(const std::string &message) {
    const std::string path = environment("NOTIFY_SOCKET");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::span room(address.sun_path);
    if (path.empty() || path.size() >= room.size()) return false;
    std::ranges::copy(path, room.begin());
    if (path.front() == '@') room.front() = '\0';
    const Fd to(::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    const auto size = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size());
    return to && ::sendto(to.get(), message.data(), message.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr *>(&address), size) >= 0;
}

// Beside the compositor: once its display is known, what came with it is noted, and only the compositor may speak for the unit.
int stand_by(Bus &bus, const std::string &unit, const Around &before) {
    if (auto done = wait_for_display(bus, time_of(bus, unit)); !done) { complain("Autoready failed: " + done.error().text); return 1; }
    auto now = around(bus);
    if (!now) { complain("Autoready failed: " + now.error().text); return 1; }
    std::erase_if(*now, [&](const auto &one) { const auto had = before.find(one.first); return had != before.end() && had->second == one.second; });
    if (!now->empty()) {
        if (about(bus, "dbus.service", "Unit", "Id") != "dbus-broker.service") {        // that one has systemd's
            Packer body;
            body.list(8, [&] { for (const auto &[name, value] : *now) body.align(8), body.text(name), body.text(value); });
            (void)bus.call({.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "UpdateActivationEnvironment", .signature = "a{ss}", .body = body.all()}, Deadline(2s));
        }
        clean_up_later(*now);
    }
    const bool starting = about(bus, unit, "Unit", "ActiveState") == "activating";
    if (!starting && about(bus, unit, "Service", "NotifyAccess") != "all") return 0;
    if (!tell_systemd(starting ? "READY=1\nNOTIFYACCESS=exec" : "NOTIFYACCESS=exec")) { complain("Autoready failed: systemd cannot be told"); return 1; }
    // systemd looks up who said it: not gone before that.
    for (const Deadline end(2s); about(bus, unit, "Service", "NotifyAccess") == "all" && !end.over();) std::this_thread::sleep_for(step);
    return 0;
}

// The words that uwsm wrote for this session, "ExecStart=/usr/bin/uwsm aux exec -- %I WORDS", quoted as for a shell. Without such a line
// they are in the session's entry.
List words_for(const std::string &id) {
    constexpr std::string_view front = "ExecStart=/usr/bin/uwsm aux exec -- %I ";
    const std::string text = text_of(session_folder() + "/systemd/user/wayland-wm@" + id + ".service.d/50_custom.conf", text_limit);
    List out;
    for (const std::string_view line : lines(text)) if (line.starts_with(front)) out = unquoted(trim(line.substr(front.size())));
    return out;
}

// Both are parts of units, and a mistake in a terminal: a second desktop would start there.
bool by_systemd() {
    if (environment("MANAGERPID") == std::to_string(::getppid())) return true;
    note("Only systemd's user manager starts this.");
    return false;
}

}

int compositor(Words words) {
    const std::string id = words.empty() ? "" : words.front();
    if (words.size() != 1 || id.empty() || !std::ranges::all_of(id, [](char c) { return is_word(c) || c == '.'; })) { note("Usage: entropy-start compositor ID.desktop"); return 2; }
    if (!by_systemd()) return 1;
    const List command = words_for(id);
    auto by_uwsm = [&] { return become(with({"/usr/bin/uwsm", "aux", "exec", "--", id}, command), deaf); };
    if (command.empty() || command.front().empty() || program(command.front()).empty()) return by_uwsm();
    auto bus = Bus::open(Bus::of_user(), Deadline(2s));
    if (!bus) return by_uwsm();
    const auto before = around(*bus);
    if (!before) return by_uwsm();
    std::string line = "Starting:";
    for (const auto &word : command) line += " " + word;
    print_line(line + "...");
    // Twice, so that it is nobody's child whom the compositor would have to bury.
    const pid_t child = ::fork();
    if (child < 0) return by_uwsm();
    if (!child) {
        if (::fork()) ::_exit(0);
        int code = 1;
        try { code = stand_by(*bus, "wayland-wm@" + id + ".service", *before); } catch (const std::exception &e) { complain("Autoready failed: " + std::string(e.what())); }
        ::_exit(code);
    }
    int how = 0;
    while (::waitpid(child, &how, 0) < 0 && errno == EINTR) {}
    return become(command, deaf);
}

int wait_environment(Words) {
    if (!by_systemd()) return 1;
    auto bus = Bus::open(Bus::of_user(), Deadline(2s));
    if (!bus) return become({"/usr/bin/uwsm", "aux", "waitenv"}, deaf);
    if (auto done = wait_for_display(*bus, time_of(*bus, "wayland-session-waitenv.service")); !done) { complain(done.error().text); return 1; }
    print_line("All expected variables appeared in activation environment.");
    return 0;
}

}
