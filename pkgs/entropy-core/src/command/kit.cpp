// Author: etonedemid
// `entropy kit`: the list. Everything else about kits is Python's (entropy/kit.py).
#include "commands.hpp"
#include "toml.hpp"
#include <set>

namespace command {
namespace {

struct Kit {
    std::string title, about;
    std::vector<std::string> packages;      // the repositories' and the AUR's
};

std::map<std::string, Kit> kits(const std::vector<std::string> &folders) {
    std::map<std::string, Kit> found;
    for (const std::string &folder : folders) {
        auto open = open_folder(folder.empty() ? "/" : folder);
        if (!open) continue;
        const auto files = entries(*open);
        if (!files) hand_over();
        for (const auto &[file, type] : *files) {
            if (!file.ends_with(".toml") || file.starts_with('.')) continue;
            try {
                if (!is_text(file)) hand_over();
                // One that cannot be used is left out with a warning, which says why: Python knows.
                const auto text = read_file(file, 1U << 20U, open->get());
                const Table table = must(text ? TomlReader::read(*text) : std::nullopt);
                Kit kit{file.substr(0, file.size() - 5), "", {}};
                for (const auto &[name, value] : table) {
                    const bool names = name == "packages" || name == "aur" || name == "services" || name == "groups";
                    if ((names || name == "title" || name == "about" || name == "notes") && value.list != names) hand_over();
                    if (names && !std::ranges::all_of(value.texts, is_package)) hand_over();
                    if (name == "title") kit.title = value.texts.front();
                    if (name == "about") kit.about = value.texts.front();
                    if (name == "packages" || name == "aur") kit.packages.insert(kit.packages.end(), value.texts.begin(), value.texts.end());
                }
                found.insert_or_assign(file.substr(0, file.size() - 5), std::move(kit));
            } catch (const ToPython &) {
                if (!completing) throw;          // one odd file, and the rest can still be offered
            }
        }
    }
    return found;
}

// Those of NAMES that neither is installed nor something installed provides: `pacman -T`, which loads every record there is.
std::set<std::string, std::less<>> missing(std::set<std::string, std::less<>> names) {
    if (names.empty()) return names;
    auto settings = read_file("/etc/pacman.conf");
    const auto local = open_folder("/var/lib/pacman/local");
    if (!settings || !local || stand_in("pacman")) hand_over();
    std::string_view part;
    for (std::string_view line : lines(*settings)) {        // its records may be elsewhere
        line = trim(line);
        if (line.starts_with('[')) part = line;
        const std::string_view name = trim(line.substr(0, line.find('=')));
        if (name == "DBPath" || name == "RootDir" || (name == "Include" && part == "[options]")) hand_over();
    }
    const auto records = entries(*local);
    if (!records) hand_over();
    std::vector<std::string> folders;
    for (const auto &[record, type] : *records) {           // NAME-VERSION-RELEASE
        if (type == DT_LNK) hand_over();
        if (type != DT_DIR) continue;
        const std::string_view all = record;
        const std::size_t release = all.rfind('-'), version = release && release != all.npos ? all.rfind('-', release - 1) : all.npos;
        if (version == all.npos) hand_over();
        if (auto it = names.find(all.substr(0, version)); it != names.end()) names.erase(it);
        folders.push_back(record);
    }
    // What one package says it stands in for is in its own file: only when there is a name left to look for.
    for (const std::string &record : folders) {
        if (names.empty()) break;
        const auto desc = read_file(record + "/desc", 1U << 20U, local->get());
        if (!desc) hand_over();
        each_provided(*desc, [&](std::string_view name) { if (auto it = names.find(name); it != names.end()) names.erase(it); });
    }
    return names;
}

bool is_added(const std::string &name) {
    return object_in("/var/lib/entropy/kits/" + name + ".json").truthy();
}

std::vector<std::string> folders() {
    std::vector<std::string> out;
    const std::string all = variable("ENTROPY_KITS").value_or("/usr/share/entropy/kits:/etc/entropy/kits");
    for (std::size_t at = 0; at <= all.size();) {
        const std::size_t end = std::min(all.find(':', at), all.size());
        out.push_back(all.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

}

std::vector<Offer> kit_names() {
    std::vector<Offer> out;
    for (const auto &[name, kit] : kits(folders())) out.push_back({name, kit.about});
    return out;
}

int tell_kit(Screen &screen, bool json) {
    const auto all = kits(folders());
    if (all.empty() && !json) hand_over();
    std::set<std::string, std::less<>> wanted;
    for (const auto &[name, kit] : all) wanted.insert(kit.packages.begin(), kit.packages.end());
    const auto lack = missing(std::move(wanted));
    Json list = Json::array();
    std::vector<Cells> rows;
    const auto room = static_cast<std::size_t>(std::max(20L, screen.columns() - 32));
    for (const auto &[name, kit] : all) {
        const bool added = is_added(name);
        const long here = std::ranges::count_if(kit.packages, [&](const std::string &p) { return !lack.contains(p); }), total = static_cast<long>(kit.packages.size());
        if (json) {
            Json one = Json::object();
            one.set("name", name);
            one.set("title", kit.title);
            one.set("about", kit.about);
            one.set("added", added);
            one.set("installed", here);
            one.set("total", total);
            list.push(std::move(one));
        } else rows.push_back({added ? "[x]" : screen.dim("[ ]"), screen.pale(clean(name)), must(cut(kit.about, room)), added ? screen.pale("added") : screen.dim(std::to_string(here) + " of " + std::to_string(total))});
    }
    if (json) {
        Json out = Json::object();
        out.set("kits", std::move(list));
        screen.line(dumped(out));
        return screen.show(0);
    }
    screen.head("kits");
    screen.table(rows, Screen::pad.substr(0, 4));
    screen.keys({{"entropy kit show NAME", "what is in it"}, {"entropy kit add NAME", "installs it"}});
    return screen.show(0);
}

}
