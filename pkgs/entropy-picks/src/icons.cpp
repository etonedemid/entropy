// Author: etonedemid
// The icon index of the app lists: a file for every icon name, asked at each opening of the menu. It does what the shell's
// bash, find and awk did (AppLibrary.qml), in the same order.
#include "picks.hpp"
#include <algorithm>
#include <dirent.h>
#include <unordered_map>

namespace picks {
namespace {

struct Listing { void operator()(DIR *folder) const { ::closedir(folder); } };
struct Best {
    std::string path;
    bool png;
    int folder, tier;
    long size;
};

class Index {
    std::unordered_map<std::string, std::size_t> at;
    std::vector<Best> best;     // in the order in which the names came
    int folder = 0;

    static long size_in(std::string_view path) {      // the first "/48x48@" or "/48x48/"
        for (std::size_t slash = path.find('/'); slash != path.npos; slash = path.find('/', slash + 1)) {
            std::size_t i = slash + 1;
            auto digits = [&] {
                const std::size_t from = i;
                while (i < path.size() && entropy::is_digit(path.at(i))) ++i;
                return path.substr(from, i - from);
            };
            const std::string_view width = digits();
            if (width.empty() || i >= path.size() || path.at(i) != 'x') continue;
            ++i;
            if (digits().empty() || i >= path.size() || (path.at(i) != '@' && path.at(i) != '/')) continue;
            return entropy::number<long>(width).value_or(0);
        }
        return 0;
    }

public:
    void next_folder() { ++folder; }
    void add(const std::string &path) {
        if (path.contains('\n') || best.size() >= 100'000) return;
        std::string name(entropy::base_name(path));
        if (const auto dot = name.rfind('.'); dot != name.npos && dot + 1 < name.size()) name.resize(dot);
        if (name.empty()) return;
        const bool png = !path.ends_with(".svg");
        const int tier = path.contains("/Adwaita/") || path.contains("/AdwaitaLegacy/") || path.contains("/hicolor/") ? 0 : path.contains("/HighContrast/") ? 2 : 1;
        const long size = png ? size_in(path) : 0;
        const auto [where, fresh] = at.try_emplace(std::move(name), best.size());
        if (fresh) { best.push_back({path, png, folder, tier, size}); return; }
        Best &had = best.at(where->second);
        const bool better = !png ? had.png || (folder == had.folder && tier < had.tier)
            : had.png && (folder < had.folder || (folder == had.folder && (tier < had.tier || (tier == had.tier && size > had.size))));
        if (better) had = {path, png, folder, tier, size};
    }
    std::string list() const {
        std::string out;
        for (bool png : {false, true})
            for (const auto &one : best)
                if (one.png == png) (out += one.path) += '\n';
        return out;
    }
};

bool picture(std::string_view name) { return name.ends_with(".svg") || name.ends_with(".png"); }

void look(Index &index, const std::string &path, bool within_pixmaps) {
    const std::string_view name = entropy::base_name(path);
    const bool wanted = within_pixmaps ? picture(name)
        : ((path.contains("/apps/") || path.contains("/devices/") || path.contains("/current/icons/")) && picture(name))
              || (path.contains("/mimetypes/") && name == "application-x-executable.png");
    if (wanted) index.add(path);
}

// find, without following links: each entry as the folder lists it, and into a folder at once. Our own theme is left out.
void walk(Index &index, const std::string &path, bool folder, int depth) {
    if (path.ends_with("/icons/Entropy")) return;
    look(index, path, false);
    if (!folder || depth > 40) return;
    const std::unique_ptr<DIR, Listing> list(::opendir(path.c_str()));
    if (!list) return;
    while (const dirent *entry = ::readdir(list.get())) {
        std::string name;
        for (char c : entry->d_name) {
            if (!c) break;
            name += c;
        }
        if (name == "." || name == "..") continue;
        const std::string child = path + (path.ends_with('/') ? "" : "/") + name;
        bool into = entry->d_type == DT_DIR;
        if (entry->d_type == DT_UNKNOWN) {
            const auto is = entropy::status(child, false);
            into = is && S_ISDIR(is->st_mode);
        }
        walk(index, child, into, depth + 1);
    }
}

}

int icon_index(Words) {
    List folders{home() + "/.local/state/entropy/current/icons", home() + "/.icons", or_else("XDG_DATA_HOME", in_home(".local/share")) + "/icons"};
    const std::string data = or_else("XDG_DATA_DIRS", "/usr/local/share:/usr/share");
    for (std::size_t from = 0; from < data.size();) {      // `read -a` with a colon
        const std::size_t to = std::min(data.find(':', from), data.size());
        if (to > from) folders.push_back(data.substr(from, to - from) + "/icons");
        from = to + 1;
    }
    Index index;
    for (const auto &folder : folders) {
        if (const auto is = entropy::status(folder); is && S_ISDIR(is->st_mode)) walk(index, folder, !entropy::is_link(folder), 0);
        index.next_folder();
    }
    const std::unique_ptr<DIR, Listing> pixmaps(::opendir("/usr/share/pixmaps"));
    while (const dirent *entry = pixmaps ? ::readdir(pixmaps.get()) : nullptr) {
        std::string name;
        for (char c : entry->d_name) {
            if (!c) break;
            name += c;
        }
        if (name != "." && name != "..") look(index, "/usr/share/pixmaps/" + name, true);
    }
    print(index.list());
    return 0;
}

}
