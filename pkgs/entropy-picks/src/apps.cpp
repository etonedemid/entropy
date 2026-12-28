// Behind the app grid and the menu: versions, removing an entry, web apps and About.
#include "picks.hpp"
#include <entropy/shell.hpp>
#include <fnmatch.h>
#include <map>
#include <set>

namespace picks {
namespace {

using entropy::is_file;

std::string data_home() { return or_else("XDG_DATA_HOME", in_home(".local/share")); }
List data_folders(std::string_view otherwise) {
    const std::string dirs = or_else("XDG_DATA_DIRS", otherwise);
    List out;
    for (std::string_view rest = dirs; !rest.empty();) {
        const std::string_view one = rest.substr(0, rest.find(':'));
        rest.remove_prefix(std::min(rest.size(), one.size() + 1));
        out.push_back(std::string(one) + "/applications");
    }
    return out;
}

void desktop_files(const std::string &folder, int depth, List &out) {
    for (const auto &entry : entropy::entries(folder)) {
        const std::string path = folder + "/" + entry.name;
        const auto s = entropy::status(path);
        if (s && S_ISDIR(s->st_mode)) {
            if (depth < 16) desktop_files(path, depth + 1, out);
        } else if (entry.name.ends_with(".desktop") && out.size() < 50000) out.push_back(path);
    }
}

int in_terminal(const std::string &command) {
    print_line("terminal");     // said first, so that the launcher gets out of the way
    // It stands on its own, not as a child the shell would take down with it.
    auto child = entropy::start({.words = {"entropy-launch-floating-terminal-with-presentation", command}});
    if (child) child->leave();
    return 0;
}

}

int launch_versions(Words) {
    List folders{data_home() + "/applications"};
    const List more = data_folders("/usr/local/share:/usr/share");
    folders.insert(folders.end(), more.begin(), more.end());
    std::map<std::string, std::string> ids;
    List files;
    for (const auto &folder : folders) {
        if (!entropy::is_folder(folder)) continue;
        List found;
        desktop_files(folder, 0, found);
        std::ranges::sort(found, in_order);
        for (const auto &file : found) {
            std::string id = file.substr(folder.size() + 1);
            id.resize(id.size() - std::string_view(".desktop").size());
            std::ranges::replace(id, '/', '-');
            ids[file] = id;
            files.push_back(file);
        }
    }
    if (files.empty()) return 0;
    const auto answer = entropy::run({.words = with({"pacman", "-Qo"}, files), .time = seconds(60), .environment = {"LC_ALL=C"}, .answer = true, .limit = text_limit});
    if (!answer) { note(answer.error().text); return 0; }
    std::set<std::string> seen;
    for (std::string_view line : entropy::lines(answer->text)) {
        const std::size_t last = line.rfind(' ');
        if (last == line.npos || last == 0) continue;
        const std::size_t name = line.rfind(' ', last - 1);
        constexpr std::string_view owned = " is owned by";
        if (name == line.npos || !line.substr(0, name).ends_with(owned) || name + 1 == last || last + 1 == line.size()) continue;
        std::string_view version = line.substr(last + 1);
        if (const auto colon = version.find(':'); colon != version.npos) version.remove_prefix(colon + 1);
        version = version.substr(0, version.rfind('-'));
        const auto id = ids.find(std::string(line.substr(0, name - owned.size())));
        if (id == ids.end() || !seen.insert(id->second).second) continue;
        print_line(id->second + "\t" + std::string(version));
    }
    return 0;
}

int remove_launcher_entry(Words words) {
    const std::string id = words.empty() ? std::string() : words[0], entry_name = words.size() > 1 ? words[1] : std::string();
    if (id.empty()) { note("Usage: entropy-remove-launcher-entry <desktop-id> <name>"); return 1; }
    if (id.contains('/') || id.contains('\n') || id.starts_with('-') || id == "." || id == ".." || id == ".desktop") { note("Invalid launcher entry: " + id); return 1; }
    const std::string file_name = id.ends_with(".desktop") ? id : id + ".desktop", own = data_home() + "/applications";
    List folders{own};
    const List more = data_folders("/usr/local/share:/usr/share");
    folders.insert(folders.end(), more.begin(), more.end());
    std::string file, folder;
    for (const auto &one : folders)
        if (is_file(one + "/" + file_name)) { folder = one; file = one + "/" + file_name; break; }
    if (file.empty()) { note("Could not find launcher entry: " + file_name); return 1; }

    const std::string name = file_name.substr(0, file_name.size() - std::string_view(".desktop").size()), text = entropy::text_of(file, 1U << 20U);
    std::string_view exec;
    for (std::string_view line : entropy::lines(text))
        if (line.starts_with("Exec=")) { exec = line.substr(5); break; }
    const bool web = exec.contains("entropy-launch-webapp") || exec.contains("entropy-webapp-handler");
    if (web || terminal_exec(exec)) {
        ::setenv("ENTROPY_REMOVE_NOTIFY", "false", 1);
        return pass({web ? "entropy-webapp-remove" : "entropy-tui-remove", name});
    }
    // One of the person's own is just removed: the link or the file, never what a link leads to.
    if (folder == own) {
        if (::unlink(file.c_str()) && errno != ENOENT) { note("cannot remove " + file); return 1; }
        (void)entropy::run({.words = {"update-desktop-database", "--", folder}, .time = seconds(30)});
        return 0;
    }
    const std::string shown = entry_name.empty() ? name : entry_name;
    const Said package = said({"pacman", "-Qqo", "--", file}, {}, true);
    if (!package.code && !package.text.empty())
        return in_terminal("echo Uninstalling " + shell_quoted(shown) + "...; sudo pacman -Rns " + shell_quoted(package.text.substr(0, package.text.find('\n'))));
    const std::string flatpak = file_name.substr(0, file_name.size() - 8);
    if (!entropy::program("flatpak").empty() && !said({"flatpak", "info", "--", flatpak}, {}, true).code) return in_terminal("flatpak uninstall " + shell_quoted(flatpak));
    note("Don't know how to uninstall " + file_name);
    return 1;
}

int focus_webapp(Words words) {
    if (words.empty()) { print_line("Usage: entropy-launch-or-focus-webapp [window-pattern] [url-and-flags...]"); return 1; }
    return become(with({"entropy-launch-or-focus", words.front(), "--", "entropy-launch-webapp"}, words.subspan(1)));
}

// Entropy's About is a window of the shell. The one in a terminal stays with the script, for a logo or a fastfetch config of one's
// own, and for when the shell is not there.
int launch_about(Words words) {
    if (!words.empty() && words.front() == "--render") return become_script("launch-about", words);
    const auto logo = entropy::read_file(in_home(".config/entropy/branding/about.txt"), 1U << 20U);
    const auto shipped = entropy::read_file("/etc/skel/.config/entropy/branding/about.txt", 1U << 20U);
    if (logo && shipped && *logo == *shipped && !is_file(or_else("XDG_CONFIG_HOME", in_home(".config")) + "/fastfetch/config.jsonc")) {
        const auto opened = entropy::Shell().call({"shell", "summon", "entropy.about", "{}"}, seconds(5));
        if (opened && *opened == "ok") return 0;
    }
    return become_script("launch-about", words);
}

}
