// Author: etonedemid
// `entropy theme install` clones a repository into ~/.config/entropy/themes, so a .git there says that a stranger wrote what is
// in it. Files that run code are left out of such a theme: Hyprland and Neovim load .lua, a terminal's settings name the program
// it starts, vscode.json names an extension to install. And links, which point wherever their author chose. A folder the person
// made, and a link to their own working copy, are theirs to fill as they like.
#include "stage.hpp"
#include "colors.hpp"
#include "places.hpp"
#include "wallpaper.hpp"
#include <algorithm>
#include <entropy/run.hpp>

using namespace entropy;

namespace theme {
namespace {

constexpr std::array<std::string_view, 5> denied{"alacritty.toml", "foot.ini", "ghostty.conf", "kitty.conf", "vscode.json"};

class Copy {
    // A theme is a few dozen files; these are far above any, and far below what fills a disk by mistake.
    static constexpr int deepest = 8;
    std::size_t files_left = 10'000;
    std::uint64_t bytes_left = 4ULL << 30U;
    bool stranger, keep, through;

    Result<> file(const Fd &from, const std::string &name, const std::string &to, const std::string &shown) {
        auto source = open_file(name, from.get(), through);
        if (!source) return std::unexpected(Error{shown + ": " + source.error().text, source.error().code});
        auto what = status(source->get());
        if (!what) return failed(errno, "cannot look at", shown);
        auto size = static_cast<std::uint64_t>(std::max<off_t>(what->st_size, 0));
        if (size > bytes_left) return too_large(shown + ": this theme is larger than a theme may be");
        bytes_left -= size;
        auto make = [&] { return Fd(open_raw(AT_FDCWD, to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, what->st_mode & 0777U)); };
        Fd target = make();
        if (!target && errno == EEXIST) {
            if (keep) return {};
            (void)::unlink(to.c_str());
            target = make();
        }
        if (!target) return failed(errno, "cannot create", to);
        if (auto done = copy_bytes(*source, target, size, shown); !done) return done;
        // The picker's thumbnails are kept by name, size and time: with the file's own time they are made once, not at every change.
        std::array<timespec, 2> times{what->st_atim, what->st_mtim};
        (void)::futimens(target.get(), times.data());
        return {};
    }
public:
    // THROUGH_LINKS: a link to a file is copied as that file. The packaged themes lead to wallpapers of another package.
    explicit Copy(bool from_stranger, bool keep_what_is_there, bool through_links) : stranger(from_stranger), keep(keep_what_is_there), through(through_links) {}

    // What is in FROM into the folder TO. HIDDEN: names with a dot in front too. One file that cannot be read is told and left out;
    // a full disk and a limit end it, because the rest would be missing too.
    Result<> folder(const Fd &from, const std::string &to, const std::string &shown, bool hidden, std::vector<std::string> *ignored, int depth = 0) {
        if (depth > deepest) return too_large(shown + ": folders in folders, more than " + std::to_string(deepest));
        if (auto made = make_folders(to); !made) return made;
        auto all = entries(from, files_left);
        if (!all) return std::unexpected(Error{shown + ": " + all.error().text, all.error().code});
        files_left -= std::min(files_left, all->size());
        for (const auto &[name, type] : *all) {
            if (name.starts_with('.') && !hidden) continue;
            std::string target = to + "/" + name, now = shown + "/" + name;
            if (ignored && (type == DT_LNK || name.ends_with(".lua") || std::ranges::find(denied, name) != denied.end())) {
                if (status_at(from.get(), name)) ignored->push_back(name);
                continue;
            }
            Result<> done;
            if (type == DT_DIR) {
                auto within = open_folder(name, from.get(), false);
                done = within ? folder(*within, target, now, hidden || !stranger, nullptr, depth + 1) : Result<>(std::unexpected(within.error()));
            } else if (type == DT_REG || (through && type == DT_LNK && is_file("/proc/self/fd/" + std::to_string(from.get()) + "/" + name))) done = file(from, name, target, now);
            else if (type == DT_LNK && !stranger && !through) {
                std::string text = link_text("/proc/self/fd/" + std::to_string(from.get()) + "/" + name);
                if (!keep) (void)::unlink(target.c_str());
                if (::symlink(text.c_str(), target.c_str()) && !(keep && errno == EEXIST)) done = failed(errno, "cannot make the link", target);
            }
            if (!done && !one_file(done.error().code)) return done;
            if (!done) note(done.error());
        }
        return {};
    }
};

// Only what can be read as a name: a file's name may hold anything, and this ends up in a terminal.
std::string printable(std::string name) {
    for (char &c : name)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = '?';
    return name;
}

}

std::string user_theme(std::string_view name) { return in_home(".config/entropy/themes/").append(name); }

Result<Staged> stage(const std::string &name, const std::string &folder) {
    Staged out;
    if (auto made = make_folders(folder); !made) return std::unexpected(std::move(made.error()));
    auto over = [&](const std::string &from, const std::string &to, bool stranger, bool keep, bool hidden, std::vector<std::string> *ignored, bool through = false) -> Result<> {
        auto source = open_folder(from);
        return source ? Copy(stranger, keep, through).folder(*source, to, from, hidden, ignored) : Result<>();
    };
    if (auto done = over(desktop_folder() + "/themes/" + name, folder, false, false, false, nullptr, true); !done) return std::unexpected(std::move(done.error()));
    // The wallpapers come in packages of their own, always to this place.
    std::string packaged = environment("ENTROPY_PACKAGED_THEMES_PATH");
    if (packaged.empty()) packaged = "/usr/share/entropy/desktop/themes";
    if (packaged != desktop_folder() + "/themes")
        if (auto done = over(packaged + "/" + name + "/backgrounds", folder + "/backgrounds", false, true, true, nullptr, true); !done) return std::unexpected(std::move(done.error()));
    std::string theirs = user_theme(name), alacritty = folder + "/alacritty.toml", colors = folder + "/colors.toml";
    bool stranger = !is_link(theirs) && is_folder(theirs + "/.git");
    if (auto done = over(theirs, folder, stranger, false, false, stranger ? &out.ignored : nullptr); !done) return std::unexpected(std::move(done.error()));
    std::erase_if(out.ignored, [](const std::string &file) {
        std::string l = lower(file);
        return l.starts_with("readme") || l.starts_with("license") || l.starts_with("changelog") || l.ends_with(".md") || l.ends_with(".txt");
    });
    std::ranges::sort(out.ignored, before);
    for (auto &file : out.ignored) file = printable(std::move(file));

    // Themes older than colors.toml have their colors in the terminal's settings. Read, never copied, from a stranger's.
    if (!is_file(colors)) {
        if (stranger && !is_file(alacritty)) alacritty = theirs + "/alacritty.toml";
        if (is_file(alacritty) && !is_link(alacritty)) {
            std::string made = from_alacritty(text_of(alacritty, text_limit));
            if (made.empty()) note("Warning: Cannot extract all normal colors from " + alacritty + ", skipping generation");
            else if (auto done = write_file(colors, made); !done) return std::unexpected(std::move(done.error()));
        }
    }
    if (wallpapers({folder + "/backgrounds", in_home(".config/entropy/backgrounds/" + name)}).empty())
        (void)run({.words = {"entropy-theme-bg-generate", folder}, .time = std::chrono::seconds(30), .complain = true});
    return out;
}

}
