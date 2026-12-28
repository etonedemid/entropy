// Author: etonedemid
#include "apps.hpp"
#include "places.hpp"
#include <algorithm>
#include <csignal>
#include <entropy/lock.hpp>
#include <entropy/run.hpp>
#include <entropy/text.hpp>

using namespace entropy;

namespace theme {
namespace {

// /proc's files say they are 0 bytes, and a process may end while one looks.
std::string process_file(pid_t pid, const std::string &name) { return text_of("/proc/" + std::to_string(pid) + "/" + name, 1U << 16U); }

bool handles(pid_t pid, int number) {
    std::string status = process_file(pid, "status");
    std::size_t at = status.find("SigCgt:");
    if (at == std::string::npos) return false;
    auto caught = entropy::number<unsigned long long>(trim(first_line(std::string_view(status).substr(at + 7))), 16);
    return caught && (*caught >> static_cast<unsigned>(number - 1) & 1U);
}

// COPY gets FROM's text, whole. It is what a program watches, so it is left alone when it says that already.
Result<> publish(const std::string &from, const std::string &copy) {
    auto text = read_file(from, text_limit);
    if (!text) return std::unexpected(std::move(text.error()));
    if (auto made = make_folders(std::string(folder_of(copy))); !made) return made;
    if (auto done = write_if_new(copy, *text); !done) return std::unexpected(std::move(done.error()));
    return {};
}

// Sets one key in somebody's JSON, by jq, which keeps the rest as it was; through a link to where the file is.
Result<> set_json(const std::string &file, const std::string &path, const std::string &value) {
    if (!is_file(file)) {
        if (auto made = make_folders(std::string(folder_of(file))); !made) return made;
        return write_file(file, "{\n  \"" + path + "\": \"" + value + "\"\n}\n");
    }
    std::string target = is_link(file) ? real_path(file) : file;
    auto now = run({.words = {"jq", "--arg", "value", value, "." + path + " = $value", target}, .answer = true, .complain = true, .limit = usual_limit});
    if (!now) return std::unexpected(std::move(now.error()));
    if (now->code || now->text.empty()) return fail("jq cannot read " + file);
    return write_file(target, now->text);
}

}

// ---- running programs
Running::Running() {
    for (const auto &[name, type] : entries("/proc")) {
        auto pid = entropy::number<pid_t>(name);
        if (!pid) continue;
        std::string comm = process_file(*pid, "comm");
        if (comm.ends_with('\n')) comm.pop_back();
        if (!comm.empty()) all.emplace_back(*pid, std::move(comm));
    }
}
std::vector<pid_t> Running::named(std::string_view name) const {
    std::vector<pid_t> out;
    for (const auto &[pid, comm] : all)
        if (comm == name) out.push_back(pid);
    return out;
}
void Running::signal(std::string_view name, int number) const {
    for (pid_t pid : named(name))
        if (handles(pid, number)) (void)::kill(pid, number);
}

void reload_terminals(const Running &running) {
    // Alacritty watches its own file, not the theme's.
    std::string alacritty = in_home(".config/alacritty/alacritty.toml");
    if (is_file(alacritty)) (void)::utimensat(AT_FDCWD, alacritty.c_str(), nullptr, 0);
    running.signal("kitty", SIGUSR1);
    running.signal("ghostty", SIGUSR2);
}

void Terminals::write(const std::string &tty, const std::string &text) {
    if (!tty.starts_with("/dev/pts/")) return;
    Fd fd(open_raw(AT_FDCWD, tty, O_WRONLY | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW));
    auto what = fd ? status(fd.get()) : std::nullopt;
    if (!what || !S_ISCHR(what->st_mode) || what->st_uid != ::getuid()) return;
    ssize_t n = ::write(fd.get(), text.data(), text.size());
    if (n == static_cast<ssize_t>(text.size()) || (n < 0 && errno != EAGAIN && errno != EINTR)) return;
    // Somebody else is writing: only a write that waits gets its turn, and then stays in one piece.
    if (::fcntl(fd.get(), F_SETFL, O_WRONLY)) return;
    late.emplace_back([fd = std::move(fd), rest = text.substr(static_cast<std::size_t>(std::max<ssize_t>(n, 0)))] {
        Deadline deadline(std::chrono::milliseconds(300));
        Waker waker(deadline);
        std::string_view left = rest;
        while (waker && !left.empty() && !deadline.over()) {
            ssize_t more = ::write(fd.get(), left.data(), left.size());
            if (more < 0 && errno != EINTR) return;
            left.remove_prefix(static_cast<std::size_t>(std::max<ssize_t>(more, 0)));
        }
    });
}

// ---- foot. It cannot load its settings again, so each of its terminals is told the colors in their own language.
void color_foot(const Running &running, const Palette &palette, Terminals &terminals) {
    auto pids = running.named("foot");
    std::string text = terminal_sequences(palette);
    if (!palette.found || pids.empty() || text.empty()) return;
    // An alpha goes in front of the background as [percent]. The last one in foot.ini wins, as it does when foot reads it.
    if (std::string_view ground = palette["background"]; !ground.empty()) {
        std::string ini = text_of(current("theme/foot.ini"));
        double alpha = 1;
        for (std::string_view line : lines(ini)) {
            line = trim_left(line);
            if (!line.starts_with("alpha")) continue;
            line = trim_left(line.substr(5));
            if (!line.starts_with('=')) continue;
            line = trim_left(line.substr(1));
            alpha = entropy::number<double>(line.substr(0, line.find_first_not_of("0123456789."))).value_or(0);
        }
        text += "\033]11;[" + std::to_string(static_cast<int>(std::clamp(alpha, 0.0, 1.0) * 100 + 0.5)) + "]" + std::string(ground) + "\007";
    }
    std::vector<std::string> done;
    auto tell = [&](const std::string &tty) {
        if (std::ranges::find(done, tty) != done.end()) return;
        done.push_back(tty);
        terminals.write(tty, text);
    };
    for (pid_t pid : pids) {
        // The kernel says which terminal each of foot's masters belongs to.
        std::string folder = "/proc/" + std::to_string(pid) + "/fdinfo";
        bool found = false;
        for (const auto &[name, type] : entries(folder)) {
            std::string info = text_of(folder + "/" + name, 1U << 16U);
            for (std::string_view line : lines(info))
                if (line.starts_with("tty-index:"))
                    if (auto index = entropy::number<unsigned>(trim(line.substr(10)))) tell("/dev/pts/" + std::to_string(*index)), found = true;
        }
        if (found) continue;
        std::string children = process_file(pid, "task/" + std::to_string(pid) + "/children");
        for (std::string_view child : words(children))
            for (const char *fd : {"1", "0", "2"})
                if (std::string tty = link_text("/proc/" + std::string(child) + "/fd/" + fd); tty.starts_with("/dev/pts/")) { tell(tty); break; }
    }
}

// ---- tmux: one question, and one script with all the answers.
namespace {
std::string tmux_line(std::initializer_list<std::string_view> arguments) {
    std::string out;
    for (std::string_view argument : arguments) {
        std::string quoted(argument);
        replace_all(quoted, "'", "'\"'\"'");
        out += (out.empty() ? "'" : " '") + quoted + "'";
    }
    return out + "\n";
}
}

void color_tmux(const Running &running, const Palette &palette, Terminals &terminals) {
    if (running.named("tmux: server").empty()) return;
    auto lists = run({.words = {"tmux", "list-sessions", "-F", "s #{session_id}", ";", "list-panes", "-a", "-F", "p #{pane_tty}", ";", "list-clients", "-F", "c #{client_name}"},
        .time = std::chrono::seconds(2), .answer = true});
    if (!lists) return;
    std::vector<std::string_view> sessions, panes, clients;
    for (std::string_view line : lines(lists->text))
        if (line.size() > 2) (line.front() == 's' ? sessions : line.front() == 'p' ? panes : clients).push_back(line.substr(2));
    if (sessions.empty()) return;

    std::string script;
    auto environment = [&](std::string_view key, std::string_view value) {
        script += tmux_line({"set-environment", "-g", key, value});
        for (std::string_view session : sessions) script += tmux_line({"set-environment", "-t", session, key, value});
    };
    // hl.env("GUM_CONFIRM_...", "#rrggbb"): the prompts of gum.
    std::string gum = text_of(current("theme/gum_env.lua"));
    for (std::string_view line : lines(gum)) {
        std::size_t at = line.find("hl.env(\"");
        if (at == std::string_view::npos) continue;
        std::string_view key = line.substr(at + 8), value;
        std::size_t end = key.find("\", \"");
        if (end == std::string_view::npos) continue;
        value = key.substr(end + 4);
        key = key.substr(0, end);
        value = value.substr(0, value.find('"'));
        if (!key.empty() && !value.empty() && std::ranges::all_of(key, [](char c) { return is_upper(c) || is_digit(c) || c == '_'; })) environment(key, value);
    }
    environment("COLORFGBG", palette["mode"] == "light" ? "0;15" : "15;0");
    std::string letters(palette["foreground"]), ground(palette["background"]), cursor(palette["cursor"]);
    if (palette.found && !letters.empty() && !ground.empty()) {
        for (const char *style : {"window-style", "window-active-style"}) script += tmux_line({"set-option", "-g", style, "fg=" + letters + ",bg=" + ground});
        // nvim and others give the cursor's color back, and without one here a terminal goes to the color it was started with.
        if (!cursor.empty()) script += tmux_line({"set-option", "-g", "cursor-colour", cursor});
    }
    std::string colors = palette.found ? terminal_sequences(palette) : std::string();
    std::ranges::sort(panes);
    panes.erase(std::ranges::unique(panes).begin(), panes.end());
    std::vector<unsigned> devices;
    for (std::string_view pane : panes) {
        terminals.write(std::string(pane), colors);
        if (auto s = status(std::string(pane)); s && pane.starts_with("/dev/pts/")) devices.push_back(static_cast<unsigned>(s->st_rdev));
    }
    // What is in front in each pane draws itself again when it hears that its window changed. Fields 7 and 8 of stat are the
    // terminal and the group in front there.
    for (const auto &[name, type] : entries("/proc")) {
        auto pid = devices.empty() ? std::nullopt : entropy::number<pid_t>(name);
        if (!pid) continue;
        std::string stat = process_file(*pid, "stat");
        auto fields = words(std::string_view(stat).substr(std::min(stat.size(), stat.rfind(')') + 1)));
        if (fields.size() < 6) continue;
        auto device = entropy::number<int>(fields[4]), front = entropy::number<int>(fields[5]);
        if (!device || !front || *front <= 1) continue;
        auto at = std::ranges::find(devices, static_cast<unsigned>(*device));
        if (at == devices.end()) continue;
        devices.erase(at);
        (void)::kill(-*front, SIGWINCH);
    }
    for (std::string_view client : clients) script += tmux_line({"refresh-client", "-t", client});
    (void)run({.words = {"tmux", "source-file", "-"}, .time = std::chrono::seconds(2), .input = std::move(script)});
}

// ---- GTK's settings
Result<> set_gnome(const Palette &palette) {
    if (environment("DBUS_SESSION_BUS_ADDRESS").empty()) return {};
    // A theme may bring the names of a GTK theme and icons of its own; other themes get Entropy's, in their own colors.
    auto own = [](const std::string &file, const std::string &folder) {
        std::string text = text_of(current("theme/") + file, 4096), name(trim(first_line(text)));
        bool plain = !name.empty() && !name.starts_with('.') && std::ranges::all_of(name, [](char c) { return is_word(c) || std::string_view(" .+-").contains(c); });
        return plain && is_folder("/usr/share/" + folder + "/" + name) ? name : std::string("Entropy");
    };
    auto now = run({.words = {"dconf", "dump", "/org/gnome/desktop/interface/"}, .answer = true});
    std::string had = now ? "\n" + now->text : std::string(), change;
    for (const auto &[key, value] : {std::pair<std::string, std::string>{"color-scheme", palette["mode"] == "light" ? "prefer-light" : "prefer-dark"}, {"gtk-theme", own("gtk.theme", "themes")}, {"icon-theme", own("icons.theme", "icons")}})
        if (std::string line = key + "='" + value + "'\n"; !had.contains("\n" + line)) change += line;
    if (change.empty()) return {};
    // One start for all of them; gsettings would take one each.
    auto done = run({.words = {"dconf", "load", "/org/gnome/desktop/interface/"}, .input = "[/]\n" + change, .complain = true});
    if (!done) return std::unexpected(std::move(done.error()));
    return done->code ? fail("dconf did not take GTK's theme") : Result<>();
}

// ---- Qt reads its colors from the theme, and its icons' name from here. Adwaita is what it falls back on.
Result<> set_qt() {
    std::string file = xdg("XDG_CONFIG_HOME", ".config") + "/qtengine/config.json";
    if (!is_file(file)) return {};
    std::string text = text_of(file);
    std::erase_if(text, is_space);
    if (text.contains("\"iconTheme\":\"Adwaita\"")) return {};
    return set_json(file, "theme.iconTheme", "Adwaita");
}

Result<> set_claude(bool activate) {
    std::string from = current("theme/claude.json"), folder = environment("CLAUDE_CONFIG_DIR");
    if (folder.empty()) folder = in_home(".claude");
    if (!is_file(from)) return activate ? fail("Claude Code theme source missing: " + from + "\nRun entropy-theme-refresh after selecting an Entropy theme.") : Result<>();
    if (!activate && !is_folder(folder)) return {};
    auto done = publish(from, folder + "/themes/entropy.json");
    return done && activate ? set_json(folder + "/settings.json", "theme", "custom:entropy") : done;
}

Result<> set_pi(bool activate) {
    std::string from = current("theme/pi.json"), folder = in_home(".pi/agent");
    if (!is_file(from)) return activate ? fail("Pi theme source missing: " + from + "\nRun entropy-theme-refresh after selecting an Entropy theme.") : Result<>();
    if (!activate && !is_folder(folder)) return {};
    auto done = publish(from, folder + "/themes/entropy-system.json");
    return done && activate ? set_json(folder + "/settings.json", "theme", "entropy-system") : done;
}

// ---- the window of the input method
Result<> set_fcitx5(bool activate, const Running &running) {
    std::string folder = xdg("XDG_DATA_HOME", ".local/share") + "/fcitx5/themes/entropy", from = current("theme/fcitx5-theme.conf");
    if (!activate && !is_folder(folder)) return {};
    if (auto made = make_folders(folder); !made) return made;
    if (is_file(from))
        if (auto done = publish(from, folder + "/theme.conf"); !done) return done;
    // Its pictures are looked for in the theme's own folder. The packaged ones are gray and suit every palette.
    std::string packaged = environment("ENTROPY_FCITX5_PACKAGED_THEME");
    if (packaged.empty()) packaged = "/usr/share/fcitx5/themes/default";
    for (const auto &[name, type] : entries(packaged))
        if (name.ends_with(".svg") && !name.starts_with('.'))
            if (auto done = point(folder + "/" + name, packaged + "/" + name); !done) return done;
    if (activate) {
        // Unless the person picked one: its settings program writes "default" even when only the font was changed.
        std::string file = real_path(xdg("XDG_CONFIG_HOME", ".config") + "/fcitx5/conf/classicui.conf"), text = text_of(file);
        while (text.ends_with('\n')) text.pop_back();
        std::string now;
        std::array<std::string, 2> had;
        constexpr std::array<std::string_view, 2> keys{"Theme=", "DarkTheme="};
        for (std::string_view line : lines(text))
            for (std::size_t i = 0; i < 2; ++i)
                if (line.starts_with(keys.at(i))) had.at(i) = line.substr(keys.at(i).size());
        for (std::string_view line : lines(text)) {
            std::string out(line);
            for (std::size_t i = 0; i < 2; ++i)
                if (line.starts_with(keys.at(i)) && (had.at(i) == "default" || had.at(i) == "default-dark")) out = std::string(keys.at(i)) + "entropy";
            (now += now.empty() ? "" : "\n") += out;
        }
        for (std::size_t i = 0; i < 2; ++i)
            if (had.at(i).empty()) ((now += now.empty() ? "" : "\n") += keys.at(i)) += "entropy";
        if (now != text) {
            if (auto made = make_folders(std::string(folder_of(file))); !made) return made;
            if (auto done = write_file(file, now + "\n"); !done) return done;
        }
    }
    // It reads its theme only when it loads its settings. It is not started for this.
    if (!running.named("fcitx5").empty())
        (void)run({.words = {"busctl", "--user", "--auto-start=no", "call", "org.fcitx.Fcitx5", "/controller", "org.fcitx.Fcitx.Controller1", "ReloadAddonConfig", "s", "classicui"}});
    return {};
}

// ---- who else has something to do
namespace {
// The browser's policy is root's to write, and says one color.
bool browser_has_work() {
    std::string hex = "#1c2027", said = text_of(current("theme/chromium.theme"), 4096);
    std::string_view rest = trim(said);
    Rgb color;
    for (std::size_t i = 0; i < 3; ++i) {
        std::size_t comma = rest.find(',');
        std::string_view one = trim(rest.substr(0, comma));
        auto value = one.size() <= 3 ? entropy::number<int>(one) : std::nullopt;
        if (!value || *value < 0 || *value > 255 || (comma == std::string_view::npos) != (i == 2)) break;
        color.part.at(i) = *value;
        if (i == 2) hex = text(color);
        else rest.remove_prefix(comma + 1);
    }
    std::string want = "{\"BrowserThemeColor\": \"" + hex + "\", \"BrowserColorScheme\": \"device\"}", folders = environment("ENTROPY_BROWSER_POLICY_DIRS");
    if (folders.empty()) folders = "/etc/chromium/policies/managed\n/etc/opt/chrome/policies/managed\n/etc/opt/edge/policies/managed\n/etc/brave/policies/managed";
    return std::ranges::any_of(lines(folders), [&](std::string_view line) {
        std::string folder(line), file = folder + "/color.json";
        if (!is_folder(folder) || is_link(folder)) return false;
        auto s = status(file, false);
        std::string text = text_of(file, 4096);
        while (text.ends_with('\n')) text.pop_back();
        return !s || !S_ISREG(s->st_mode) || s->st_uid || s->st_gid || (s->st_mode & 07777U) != 0644 || text != want;
    });
}
// So are the colors of the start-up picture and the login; only members of wheel may change them without a password.
bool splash_has_work(const Palette &palette) {
    if (::geteuid()) {
        std::string groups = text_of("/etc/group");
        std::vector<gid_t> mine(static_cast<std::size_t>(std::max(::getgroups(0, nullptr), 0)));
        if (::getgroups(static_cast<int>(mine.size()), mine.data()) < 0) return true;
        mine.push_back(::getegid());
        bool wheel = false;
        for (std::string_view line : lines(groups))
            if (line.starts_with("wheel:")) {
                std::string_view id = line.substr(6);
                id.remove_prefix(std::min(id.size(), id.find(':') + 1));
                auto number = entropy::number<gid_t>(id.substr(0, id.find(':')));
                wheel = number && std::ranges::find(mine, *number) != mine.end();
            }
        if (!wheel) return false;
    }
    std::string file = environment("ENTROPY_SPLASH_COLORS_PATH");
    if (file.empty()) file = "/var/lib/entropy/login/colors";
    std::string want;
    for (auto [name, first, second, otherwise] : std::initializer_list<std::array<std::string_view, 4>>{{"background", "splash_background", "background", "#1a1b26"},
             {"foreground", "splash_foreground", "foreground", "#c0caf5"}, {"accent", "splash_accent", "accent", "#a8cd76"}, {"error", "splash_error", "red", "#f7768e"}}) {
        std::string color(otherwise);
        for (std::string_view key : {second, first}) {
            std::string value(palette[key]);
            if (!value.starts_with('#')) value.insert(0, "#");
            if (auto found = parse(value)) color = text(*found);
        }
        ((want += name) += "=") += color + "\n";
    }
    return text_of(file, 4096) != want || !is_file(std::string(folder_of(file)) + "/shutdown.png");
}
}

bool has_work(std::string_view name, const Palette &palette) {
    auto folder = [](const char *variable, std::string_view otherwise) {
        std::string path = environment(variable);
        return path.empty() ? in_home(otherwise) : path;
    };
    if (name == "browser") return browser_has_work();
    if (name == "splash") return splash_has_work(palette);
    if (name == "vscode") return std::ranges::any_of(std::array{"code", "code-insiders", "codium", "/usr/bin/cursor"}, [](const char *editor) { return !program(editor).empty(); });
    if (name == "obsidian") return is_file(in_home(".config/obsidian/obsidian.json"));
    if (name == "hermes") return is_file(folder("HERMES_HOME", ".hermes") + "/config.yaml");
    if (name == "t3code") return is_folder(folder("T3CODE_HOME", ".t3") + "/userdata");
    if (name == "herdr-app") return is_folder(folder("HERDR_APP_HOME", ".config/herdr-app"));
    if (name == "keyboard") return is_file(current("theme/keyboard.rgb")) && (is_folder("/sys/bus/hid/drivers/razerkbd") || !program("asusctl").empty() || !program("qmk_hid").empty());
    return true;
}

}
