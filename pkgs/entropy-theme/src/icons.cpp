// Author: etonedemid
// A set is a folder: NAME.svg.tpl is drawn in the theme's colors, NAME.svg is used as it is. A person's set lies over the
// packaged one of the same name, drawing by drawing. A set that is not there draws nothing: every app has its own icon then.
#include "icons.hpp"
#include "places.hpp"
#include "templates.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <sys/time.h>
#include <thread>

using namespace entropy;

namespace theme {
namespace {

using Set = std::map<std::string, std::string>;     // NAME.svg and the file it comes from

void add(Set &set, const std::string &folder) {
    // What a stranger's repository links to is wherever its author chose.
    bool stranger = exists(folder + "/.git");
    auto found = entries(folder);
    for (std::string_view end : {".svg", ".svg.tpl"})
        for (const auto &[name, type] : found) {
            if (!name.ends_with(end) || name.starts_with('.') || (type == DT_LNK && stranger)) continue;
            std::string file = folder + "/" + name;
            if (type == DT_REG || is_file(file)) set.insert_or_assign(name.substr(0, name.rfind(".svg") + 4), file);
        }
}

Table icon_colors(const Palette &palette) {
    Table roles = icon_roles(palette);
    if (roles.empty()) return {};
    Table all = palette.all;
    for (auto &[name, value] : roles) all.insert_or_assign(name, value);
    return all;
}

// Every drawing as it will be, or nothing for a template without colors. One that cannot be read is left out.
struct Drawn {
    std::string name, text;
};
Result<std::vector<Drawn>> drawn(const Set &set, const Table &colors) {
    Templates templates(colors);
    std::vector<Drawn> out;
    out.reserve(set.size());
    std::size_t room = 64U << 20U;      // all of them are in memory at once; the largest set there is takes one megabyte
    for (const auto &[name, file] : set) {
        bool made = file.ends_with(".tpl");
        if (made && colors.empty()) continue;
        auto text = read_file(file, text_limit);
        if (!text) { note(text.error()); continue; }
        out.push_back({name, made ? templates.render(*text) : std::move(*text)});
        if (out.back().text.size() > room) return too_large("the icon set is larger than one may be");
        room -= out.back().text.size();
    }
    return out;
}

Result<> write_folder(const std::string &folder, const std::vector<Drawn> &all) {
    if (::mkdir(folder.c_str(), 0777)) return failed(errno, "cannot make the folder", folder);
    std::array<Result<>, 4> done;       // one for each hand
    std::atomic<bool> good = true;
    std::vector<std::jthread> hands;
    // The file system is what takes the time: four at once need half of it, more need more again.
    for (std::size_t hand = 0; hand < done.size(); ++hand)
        hands.emplace_back([&, hand, &mine = done.at(hand)] {
            try {
                for (std::size_t i = hand; i < all.size() && good; i += done.size()) if (mine = create_file(folder + "/" + all[i].name, all[i].text); !mine) good = false;
            } catch (...) { good = false; }
        });
    hands.clear();
    for (Result<> &one : done) if (!one) return std::move(one);
    return good ? Result<>() : fail("no memory for the icons");
}

std::string next_folder() { return current(".icons.next"); }

}

std::string icon_set() {
    std::string name = text_of(current("icons.name"), 256);
    while (name.ends_with('\n')) name.pop_back();
    return name.empty() ? "entropy" : name;
}

Result<IconSet> IconSet::draw(const Palette *palette) {
    if (auto made = make_folders(current("")); !made) return std::unexpected(std::move(made.error()));
    auto lock = Lock::take(current(".icons.lock"), Deadline(std::chrono::seconds(20)));
    if (!lock) return std::unexpected(std::move(lock.error()));
    IconSet self(std::move(*lock));
    Set set;
    if (std::string name = icon_set(); !name.contains('/') && !name.starts_with('.')) {
        add(set, desktop_folder() + "/icons/" + name);
        add(set, in_home(".config/entropy/icons/" + name));
    }
    auto all = drawn(set, icon_colors(palette ? *palette : read_palette(current("theme/colors.toml"))));
    if (!all) return std::unexpected(std::move(all.error()));

    std::vector<std::string> had;
    std::string icons = current("icons");
    for (auto &[name, type] : entries(icons))
        if (name.ends_with(".svg") && !name.starts_with('.')) had.push_back(std::move(name));
    std::ranges::sort(had);
    self.names_changed = !std::ranges::equal(had, *all, {}, {}, &Drawn::name);
    // The same theme once more: they are read again, which costs a tenth of writing them.
    self.same = !self.names_changed && is_folder(icons) && std::ranges::all_of(*all, [&](const Drawn &one) { return text_of(icons + "/" + one.name, one.text.size() + 1) == one.text; });
    if (self.same) return self;
    if (auto gone = remove_tree(next_folder()); !gone) return std::unexpected(std::move(gone.error()));
    if (auto done = write_folder(next_folder(), *all); !done) return std::unexpected(std::move(done.error()));
    return self;
}

Result<> IconSet::put() {
    if (!same)
        if (auto done = swap_names(next_folder(), current("icons")); !done) return done;
    // The script linked every icon into the person's icon folder too, where another system on this home would show them.
    std::string links = xdg("XDG_DATA_HOME", ".local/share") + "/icons/hicolor/scalable/apps", icons = current("icons/");
    for (const auto &[name, type] : entries(links))
        if (type == DT_LNK && link_text(links + "/" + name).starts_with(icons) && !::unlink((links + "/" + name).c_str())) names_changed = true;
    // The shell draws its icons again when the first number changes, and looks for new ones when the second does.
    std::string said = text_of(current("icons.revision"), 256);
    if (same && !names_changed && !said.empty()) return {};
    auto numbers = words(first_line(said));
    timeval now{};
    ::gettimeofday(&now, nullptr);
    auto drawn_at = static_cast<unsigned long long>(now.tv_sec) * 1'000'000 + static_cast<unsigned long long>(now.tv_usec);
    auto linked_at = names_changed ? drawn_at : numbers.size() > 1 ? number<unsigned long long>(numbers[1]).value_or(0) : 0;
    return write_file(current("icons.revision"), std::to_string(drawn_at) + "\t" + std::to_string(linked_at) + "\n");
}

void sweep_icons() {
    // Only when nobody draws there at this moment.
    if (auto lock = Lock::take(current(".icons.lock"), Deadline(std::chrono::seconds(20))))
        if (auto gone = remove_tree(next_folder()); !gone) note(gone.error());
}

Result<> draw_icon_templates(const Palette &palette, const std::string &set, const std::string &out) {
    Table colors = icon_colors(palette);
    if (colors.empty()) return {};
    Templates templates(colors);
    for (const auto &[name, type] : entries(set)) {
        std::string to = out + "/" + name.substr(0, name.size() - std::min<std::size_t>(name.size(), 4));
        if (!name.ends_with(".svg.tpl") || name.starts_with('.') || is_file(to)) continue;
        auto text = read_file(set + "/" + name, text_limit);
        if (!text) return std::unexpected(std::move(text.error()));
        if (auto done = write_file(to, templates.render(*text)); !done) return done;
    }
    return {};
}

}
