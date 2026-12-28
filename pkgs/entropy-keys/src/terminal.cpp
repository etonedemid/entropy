// Author: etonedemid
// Super + Enter: a terminal in the folder of the one in front. entropy-launch-terminal, -launch-tui and -cmd-terminal-cwd.
#include "terminal.hpp"
#include "chosen.hpp"
#include "json.hpp"
#include "keys.hpp"
#include "pass.hpp"
#include <entropy/hypr.hpp>

using namespace entropy;

namespace keys {

std::optional<Terminal> terminal_in(std::string_view entry) {
    Terminal out;
    std::string folder, name, command;      // the older words, which count when the newer ones are missing
    bool inside = false;
    for (std::string_view line : lines(entry)) {
        line = without_return(line);
        constexpr std::string_view section = "[Desktop Entry]";
        if (line.starts_with(section) && line.find_first_not_of(" \t", section.size()) == std::string_view::npos) { inside = true; continue; }
        if (line.starts_with('[')) {
            if (inside) break;
            continue;
        }
        if (!inside) continue;
        if (line == "Hidden=true" || line == "DBusActivatable=true" || line.starts_with("OnlyShowIn=") || line.starts_with("NotShowIn=")) return std::nullopt;
        std::size_t sign = line.find('=');
        if (sign == std::string_view::npos) continue;
        std::string_view key = line.substr(0, sign), value = line.substr(sign + 1);
        // Of several, the last newer one; an older one only while there is none.
        auto first = [&](std::string &place, const std::string &newer) { if (newer.empty() && place.empty()) place = value; };
        if (key == "TryExec") out.try_program = value;
        else if (key == "Exec") out.program = value;
        else if (key == "X-TerminalArgDir") out.folder = value;
        else if (key == "TerminalArgDir") first(folder, out.folder);
        else if (key == "X-TerminalArgAppId") out.name = value;
        else if (key == "TerminalArgAppId") first(name, out.name);
        else if (key == "X-TerminalArgExec") out.command = value;
        else if (key == "TerminalArgExec") first(command, out.command);
    }
    if (out.folder.empty()) out.folder = folder;
    if (out.name.empty()) out.name = name;
    if (out.command.empty()) out.command = command;
    auto simple = [](std::string_view text, std::string_view marks) { return std::ranges::none_of(text, [&](char c) { return is_space(c) || marks.contains(c); }); };
    if (out.program.empty() || !simple(out.program, "\"'\\%") || !simple(out.folder, "\"'\\") || !simple(out.name, "\"'\\") || !simple(out.command, "\"'\\")) return std::nullopt;
    return out;
}

Leads leads(std::string_view stat) {
    // "4242 (a name) S parent group session terminal ..."
    std::size_t behind = stat.rfind(") ");
    if (behind == std::string_view::npos) return {};
    const auto fields = words(stat.substr(behind + 2));
    if (fields.size() < 5) return {};
    return {number<long>(fields[3]).value_or(0), number<long>(fields[4]).value_or(0)};
}

namespace {

using List = std::vector<std::string>;

// Of a process that is gone, or somebody else's: "".
std::string linked(const std::string &process, std::string_view what) { return link_text("/proc/" + process + "/" + std::string(what)); }

// Nothing where Hyprland cannot be asked, "" where no window is in front.
std::optional<std::string> active_process() {
    auto said = hyprland_ask("j/activewindow");
    if (!said) return std::nullopt;
    auto window = said ? Json::read(*said) : std::nullopt;
    auto pid = window ? (*window)["pid"].number<long>() : std::nullopt;
    return pid && *pid > 0 ? std::to_string(*pid) : std::string();
}

// The folder of the shell in the terminal PROCESS; nothing when a script has to ask kitty.
std::optional<std::string> folder_in(const std::string &process) {
    if (!process.empty()) {
        if (!all_digits(process)) return std::nullopt;
        if (auto is = status(session_folder() + "/entropy-kitty-" + process); is && S_ISSOCK(is->st_mode)) return std::nullopt;
        long shell = 0;
        for (const auto &task : entries("/proc/" + process + "/task")) {
            const std::string children = text_of("/proc/" + process + "/task/" + task.name + "/children", 1U << 16U);
            for (std::string_view child : words(children)) shell = std::max(shell, number<long>(child).value_or(0));
        }
        if (shell) {
            // A terminal's shell leads a session on its terminal. A shell that a browser started does not: then it is the home folder.
            const std::string id = std::to_string(shell), stat = text_of("/proc/" + id + "/stat", 4096);
            auto [session, terminal] = leads(stat);
            const std::string shells = text_of("/etc/shells", text_limit), program = linked(id, "exe");
            const auto known = lines(shells);
            if (session == shell && terminal != 0 && std::ranges::find(known, std::string_view(program)) != known.end())
                if (std::string folder = linked(id, "cwd"); is_folder(folder)) return folder;
        }
    }
    return home();
}

struct Pick {
    Terminal terminal;
    bool found = false;
};
// The first terminal of the lists that is there, as long as the lists and its entry are simple.
Pick pick() {
    const auto data = data_folders();
    auto folders = config_folders();
    for (const auto &folder : data)
        if (!folder.empty()) folders.push_back(folder + "/xdg-terminal-exec");
    auto names = desktops();
    for (auto &name : names) name += "-";
    names.emplace_back();
    List without;
    auto there = [](const std::string &name) { return !program(name).empty(); };
    for (const auto &folder : folders) {
        if (folder.empty()) continue;
        for (const auto &name : names) {
            const auto list = read_file(folder + "/" + name + "xdg-terminals.list", text_limit);
            if (!list) continue;
            for (std::string_view line : lines(*list)) {
                line = without_return(line);
                if (line.starts_with('-')) { without.emplace_back(line.substr(1)); continue; }
                if (line.empty() || line.starts_with('#') || line.starts_with('/')) continue;
                if (line.contains(':') || line.starts_with('+')) return {};
                if (std::ranges::find(without, line) != without.end()) continue;
                for (const auto &place : data) {
                    const auto text = read_file(place + "/applications/" + std::string(line), text_limit);
                    if (!text) continue;
                    auto terminal = terminal_in(*text);
                    if (!terminal) return {};
                    if ((!terminal->try_program.empty() && !there(terminal->try_program)) || !there(terminal->program)) break;
                    return {std::move(*terminal), true};
                }
            }
        }
    }
    return {};
}

// As `exec setsid`: a session of its own, by way of a child where we lead a group, which Hyprland's children do.
int become_apart(List words) {
    if (::getpgrp() == ::getpid()) {
        pid_t child = ::fork();
        if (child > 0) return 0;
        if (child < 0) note("cannot fork: " + std::generic_category().message(errno));
    }
    (void)::setsid();
    return become(std::move(words));
}

int launch(Words words) {
    std::string process, folder, name;
    List command, others;
    bool simple = true;
    for (; !words.empty(); words = words.subspan(1)) {
        const std::string &word = words.front();
        auto value = [&](std::string_view option) { return word.substr(option.size()); };
        if (word.starts_with("--pid=")) process = value("--pid=");
        else if (word.starts_with("--dir=")) folder = value("--dir=");
        else if (word.starts_with("--app-id=") && word.size() > 9) name = value("--app-id="), others.push_back(word);
        else {
            // The command, or an option that only xdg-terminal-exec knows.
            others.insert(others.end(), words.begin(), words.end());
            bool marked = word == "-e" || word == "--";
            if (word.starts_with('-') && !marked) simple = false;
            else command.assign(words.begin() + (marked ? 1 : 0), words.end()), simple = !command.empty();
            break;
        }
    }
    if (folder.empty()) {
        auto front = process.empty() ? active_process() : std::optional(process);
        auto found = front ? folder_in(*front) : std::nullopt;
        folder = found ? *found : said_by({"entropy-cmd-terminal-cwd", process}).value_or(home());
    }
    // OOMPolicy=continue: a program in there that takes too much memory goes alone, not with the terminal and everything in it.
    List start{"uwsm-app", "-p", "OOMPolicy=continue", "--"};
    auto [terminal, known] = simple ? pick() : Pick();
    auto option = [&](const std::string &how, const std::string &what) {
        if (how.ends_with('=')) start.push_back(how + what);
        else start.push_back(how), start.push_back(what);
    };
    if (known && (name.empty() || !terminal.name.empty()) && (command.empty() || (!terminal.command.empty() && !terminal.command.ends_with('=')))) {
        start.push_back(terminal.program);
        if (!terminal.folder.empty()) option(terminal.folder, folder);
        else if (::chdir(folder.c_str())) note("cannot go to " + folder + ": " + std::generic_category().message(errno));
        if (!name.empty()) option(terminal.name, name);
        if (!command.empty()) start.push_back(terminal.command);
        start.insert(start.end(), command.begin(), command.end());
    } else {
        start.insert(start.end(), {"xdg-terminal-exec", "--dir=" + folder});
        start.insert(start.end(), others.begin(), others.end());
    }
    return become_apart(std::move(start));
}

// Where we are, by the name that the caller knows it by: PWD, as long as that is this folder.
std::string working_folder() {
    std::string named = environment("PWD");
    auto is = named.starts_with('/') ? status(named) : std::nullopt, here = status(".");
    return is && here && is->st_ino == here->st_ino && is->st_dev == here->st_dev ? named : link_text("/proc/self/cwd");
}

// As `basename`.
std::string last_part(std::string_view path) {
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    return std::string(path == "/" ? path : base_name(path));
}

}

int terminal_folder(Words words) {
    auto process = words.empty() || words.front().empty() ? active_process() : std::optional(words.front());
    auto folder = process ? folder_in(*process) : std::nullopt;
    if (!folder) return become_script("cmd-terminal-cwd", words);
    print_line(is_folder(*folder) ? *folder : home());
    return 0;
}

int launch_terminal(Words words) { return launch(words); }

int launch_tui(Words words) {
    const Words all = words;
    std::string id, title;
    for (; !words.empty(); words = words.subspan(1)) {
        const std::string &word = words.front();
        if (word.starts_with("--app-id=")) id = word.substr(9);
        else if (word.starts_with("--title=")) title = word.substr(8);
        else break;
    }
    // Somebody who works on the desktop itself has another launcher in there.
    if (words.empty() || desktop_folder() != "/usr/share/entropy/desktop") return become_script("launch-tui", all);
    if (id.empty()) id = "org.entropy." + last_part(words.front());
    // Without --title the window is named after what it runs, also behind `env -u NAME A=b`.
    if (title.empty()) {
        title = words.front();
        if (title == "env")
            for (std::size_t i = 1; i < words.size(); ++i) {
                if (words[i] == "-u") { ++i; continue; }
                if (!words[i].starts_with('-') && !words[i].contains('=')) { title = words[i]; break; }
            }
        title = last_part(title);
    }
    // An agent runs its commands without colors and paging. A window is for a person, so that pair stops here; a choice of the person's own stays.
    if (environment("NO_COLOR") == "1" && environment("PAGER") == "cat") {
        if (environment("GIT_PAGER") == "cat") ::unsetenv("GIT_PAGER");
        ::unsetenv("NO_COLOR"), ::unsetenv("PAGER");
    }
    // The title is set from inside: given to the terminal, it would be its first title, which Hyprland's rules look at, and stay for good.
    List call{"--dir=" + working_folder(), "--app-id=" + id, "-e", "sh", "-c", R"(printf "\033]2;%s\007" "$1"; shift; exec "$@")", "_", title};
    call.insert(call.end(), words.begin(), words.end());
    return launch(call);
}

}
