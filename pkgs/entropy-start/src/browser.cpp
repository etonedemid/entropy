// Author: etonedemid
// The ordinary browser, for links and for its key: the one that runs gets the address over its own socket, else one is started.
#include "pass.hpp"
#include "program.hpp"
#include "start.hpp"
#include <chrono>
#include <entropy/socket.hpp>

using namespace entropy;

namespace start {
namespace {

// What a browser of Chromium's family calls its folder and its file of flags. Only the browsers themselves: a wrapper in their place
// may choose a profile or add flags of its own, which only running it can do.
struct Family {
    std::string_view program, profile, flags;
};
constexpr auto families = std::to_array<Family>({
    {"/usr/bin/chromium", "chromium", "chromium-flags.conf"}, {"/usr/bin/google-chrome-stable", "google-chrome", "chrome-flags.conf"},
    {"/usr/bin/brave", "BraveSoftware/Brave-Browser", "brave-flags.conf"}, {"/usr/bin/brave-origin", "BraveSoftware/Brave-Origin", "brave-origin-flags.conf"},
    {"/usr/bin/microsoft-edge-stable", "microsoft-edge", "microsoft-edge-stable-flags.conf"},
});

// Flags that the whole browser took when it started. Any other may be meant for each start of it.
bool once_for_all(std::string_view flag) {
    for (std::string_view start : {"--ozone-platform=", "--ozone-platform-hint=", "--password-store=", "--enable-features=", "--disable-features=", "--load-extension=", "--use-gl=", "--use-angle=",
             "--wayland-text-input-version="})
        if (flag.starts_with(start)) return true;
    for (std::string_view whole : {"--no-default-browser-check", "--no-first-run", "--enable-gpu-rasterization", "--enable-zero-copy", "--enable-wayland-ime", "--ignore-gpu-blocklist"})
        if (flag == whole) return true;
    return false;
}

bool handed(const std::string &browser, Words words) {
    const std::string path = program(browser);
    auto family = std::ranges::find(families, path, &Family::program);
    if (family == families.end()) return false;
    // Another data folder is another browser.
    if (!environment("CHROME_USER_DATA_DIR").empty() || !environment("CHROME_CONFIG_HOME").empty()) return false;
    if (std::ranges::any_of(words, [](const std::string &word) { return word.starts_with("--user-data-dir"); })) return false;
    const std::string config = or_else("XDG_CONFIG_HOME", in_home(".config")) + "/";
    // It lies in /tmp, where somebody else could make one after a crash: only one of our own gets the address.
    const std::string socket = (config + "/").append(family->profile) + "/SingletonSocket";
    auto what = status(socket);
    if (!what || !S_ISSOCK(what->st_mode) || what->st_uid != ::geteuid()) return false;
    for (const std::string &file : {"/etc/" + std::string(family->flags), config + std::string(family->flags)}) {
        const std::string text = text_of(file, text_limit);
        for (std::string_view line : lines(text))
            for (std::string_view flag : entropy::words(line.substr(0, line.find('#'))))
                if (!once_for_all(flag)) return false;
    }
    std::string here = environment("PWD");
    if (here.empty()) here = link_text("/proc/self/cwd");
    std::string message = "START" + std::string(1, '\0') + here + std::string(1, '\0') + "browser";
    for (const auto &word : words) (message += '\0') += word;
    if (words.empty()) message += '\0';     // as the script's printf, which goes once through its pattern without words too
    Deadline deadline(std::chrono::seconds(2));
    auto line = connect_unix(socket, deadline);
    if (!line || !say(*line, message, deadline)) return false;
    ::shutdown(line->get(), SHUT_WR);
    auto said = listen_to(*line, deadline, 'K', 4096);
    return said && *said == "ACK";
}

struct Entry {
    std::string program, name;      // Exec's first word, and StartupWMClass
};
Entry entry_of(const std::string &file) {
    Entry out;
    for (const auto &folder : split(or_else("XDG_DATA_HOME", in_home(".local/share")) + ":" + or_else("XDG_DATA_DIRS", "/usr/local/share:/usr/share"), ':')) {
        const auto text = read_file(folder + "/applications/" + file, text_limit);
        if (!text) continue;
        for (std::string_view line : lines(*text)) {
            if (line.ends_with('\r')) line.remove_suffix(1);
            constexpr std::string_view exec = "Exec=", name = "StartupWMClass=";
            if (out.program.empty() && line.starts_with(exec)) out.program = line.substr(exec.size(), line.find(' ') - std::min(line.find(' '), exec.size()));
            else if (out.name.empty() && line.starts_with(name)) out.name = line.substr(name.size());
            if (!out.program.empty() && !out.name.empty()) break;
        }
        break;
    }
    return out;
}

// What the browser calls a window that keeps nothing.
std::string private_flag(const std::string &browser) {
    if (browser.contains("Ladybird") || browser.contains("ladybird")) return "--temporary-profile";     // it has no such window; a profile that goes with it is the nearest
    const std::string path = program(browser);
    // To ask one of these starts all of it, only to print its help.
    if (path == "/usr/bin/firefox") return "--private-window";
    if (std::ranges::find(families, path, &Family::program) == families.end())
        if (auto help = said_by({browser, "--help"}, std::chrono::seconds(10)); help && help->contains("MOZ_LOG")) return "--private-window";
    return browser.contains("edge") ? "--inprivate" : "--incognito";
}

}

int hand_to_browser(Words words) { return !words.empty() && handed(words.front(), words.subspan(1)) ? 0 : 1; }

int browser(Words words) {
    const Entry entry = entry_of(said_by({"entropy-cmd-default-browser"}).value_or(std::string()));
    if (entry.program.empty()) {
        note("entropy-launch-browser: no default browser found; set one with 'entropy default browser <browser>'");
        auto said = [](const char *key) { return said_by({"entropy-i18n", key}).value_or(std::string()); };
        (void)finish({"entropy-notification-send", "-u", "critical", "-g", "󰖟", said("browser.notFound"), said("browser.notFoundHint")}, std::chrono::seconds(5));
        return 1;
    }
    List start(words.begin(), words.end());
    if (std::ranges::contains(start, "--private")) std::ranges::replace(start, std::string("--private"), private_flag(entry.program));
    if (!handed(entry.program, start)) {
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        List run{"systemd-run", "--user", "--quiet", "--collect", "--unit=entropy-browser-" + std::to_string(std::chrono::nanoseconds(now).count()), "--property=StandardOutput=null",
            "--property=StandardError=null", "uwsm-app", "--", entry.program};
        run.insert(run.end(), start.begin(), start.end());
        if (auto code = finish(std::move(run), std::chrono::seconds(30)); !code) note(code.error().text);
    }
    auto address = std::ranges::find_if(words, [](const std::string &word) { return word != "--private"; });
    if (address == words.end() || address->empty() || environment("HYPRLAND_INSTANCE_SIGNATURE").empty()) return 0;
    // The program's name is only a guess at what its windows are called; the entry may say it.
    std::string guess(base_name(entry.program));
    if (constexpr std::string_view stable = "-stable"; guess.size() > stable.size() && guess.ends_with(stable)) guess.resize(guess.size() - stable.size());
    if (entry.name.empty() || focus("^" + entry.name + "$")) (void)focus("^" + guess + ".*$");
    return 0;
}

}
