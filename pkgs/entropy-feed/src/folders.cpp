// Author: etonedemid
// Two of the places: the input devices that the kernel and udev list, and the owner's plugins.
#include "feed.hpp"
#include <cstring>
#include <map>
#include <sys/inotify.h>

using namespace entropy;

namespace feed {

Result<Folders> Folders::open() {
    Folders out;
    out.fd = Fd(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    if (!out.fd) return failed(errno, "cannot watch folders");
    return out;
}

Result<int> Folders::add(const std::string &path, std::uint32_t what) {
    const int folder = ::inotify_add_watch(fd.get(), path.c_str(), what | IN_ONLYDIR);
    if (folder < 0) return failed(errno, "cannot watch", path);
    return folder;
}

void Folders::drop(int folder) { ::inotify_rm_watch(fd.get(), folder); }

Result<std::vector<Folders::Change>> Folders::read() {
    std::vector<Change> out;
    std::array<char, 1U << 16U> buffer;
    for (int round = 0; round < 16; ++round) {      // the others want their turn
        const ssize_t n = ::read(fd.get(), buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) break;
        if (n <= 0) return failed(errno, "cannot hear of changes");
        for (std::string_view rest(buffer.data(), static_cast<std::size_t>(n)); rest.size() >= sizeof(inotify_event);) {
            inotify_event head{};
            std::memcpy(&head, rest.data(), sizeof head);
            rest.remove_prefix(sizeof head);
            const auto name = rest.substr(0, head.len);
            rest.remove_prefix(name.size());
            out.push_back({head.wd, head.mask, std::string(name.substr(0, name.find('\0')))});
        }
    }
    return out;
}

namespace {

// Hyprland tells of no device that comes or goes. The kernel makes and removes its nodes in /dev/input, and udev writes it down once it
// is done with it, which is when Hyprland gets it: character devices of major number 13. /dev tells when its folder input comes back.
class Input final : public Place {
    static constexpr std::uint32_t what = IN_CREATE | IN_DELETE | IN_DELETE_SELF | IN_MOVED_TO;
    Loop &loop;
    Shell &shell;
    Folders folders;
    std::string nodes, parent, records;
    int nodes_at = -1, parent_at = -1, records_at = -1;
    Loop::Watch heard;

    void hear() {
        auto all = folders.read();
        if (!all) return loop.fail(Part::input, all.error().text);
        bool news = false;
        for (const auto &one : *all) {
            if (one.what & IN_Q_OVERFLOW) news = true;
            else if (one.what & IN_IGNORED) (one.folder == nodes_at ? nodes_at : one.folder == records_at ? records_at : parent_at) = -1;
            else if (one.folder == nodes_at) news = true;
            else if (one.folder == records_at) news = news || one.name.starts_with("c13:");
            else if (one.folder == parent_at && one.what & IN_CREATE && one.name == base_name(nodes)) {
                if (auto again = folders.add(nodes, what)) nodes_at = *again;
                news = true;
            }
        }
        if (nodes_at < 0 && parent_at < 0) return loop.fail(Part::input, "there is no folder left to watch");
        if (news) shell.say("input");
    }
public:
    Input(Loop &l, Shell &s, Folders f) : loop(l), shell(s), folders(std::move(f)) {}
    Result<> begin(const Json &order) {
        nodes = order["nodes"].str(), parent = order["parent"].str(), records = order["records"].str();
        // /dev/input is watched before anybody asks what is there.
        Result<int> first = folders.add(parent, IN_CREATE), second = folders.add(nodes, what);
        parent_at = first.value_or(-1), nodes_at = second.value_or(-1), records_at = folders.add(records, what).value_or(-1);
        if (nodes_at < 0 && parent_at < 0) return std::unexpected(std::move(first.error()));
        if (nodes_at < 0 && second.error().code != ENOENT) return std::unexpected(std::move(second.error()));
        heard = loop.when(Part::input, folders.end(), POLLIN, [this](short) { hear(); });
        shell.say("up", "input");
        return {};
    }
};

// A folder of folders, one for each plugin, and all that is in them. The shell hears the plugin's name once for a burst.
class Plugins final : public Place {
    static constexpr std::uint32_t what = IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ONLYDIR | IN_DONT_FOLLOW;
    static constexpr std::size_t most = 16384, deepest = 40;
    Loop &loop;
    Shell &shell;
    Folders folders;
    std::string top;
    int top_at = -1;
    std::map<int, std::string> names;       // of each folder we watch, from the top: "" or "clock/ui"
    Loop::Watch heard;
    Loop::Timer again;

    // Hidden ones beside the plugins are half copied or half deleted; Git's and Python's own files are no change of a plugin.
    static bool ours(std::string_view folder, std::string_view name) { return folder.empty() ? !name.starts_with('.') : name != ".git" && name != "__pycache__"; }
    static std::string below(std::string_view folder, std::string_view name) { return folder.empty() ? std::string(name) : std::string(folder) + "/" + std::string(name); }
    static std::string_view plugin(std::string_view path) { return path.substr(0, path.find('/')); }

    // FOLDER and what is below. One that is gone again by now is no error; a kernel that watches no more for us is.
    Result<> watch(const std::string &folder) {
        std::vector<std::string> open{folder};
        while (!open.empty()) {
            const std::string now = std::move(open.back());
            open.pop_back();
            const std::string path = now.empty() ? top : top + "/" + now;
            // The top may be a link of the owner's.
            auto at = folders.add(path, now.empty() ? (what & ~std::uint32_t{IN_DONT_FOLLOW}) | IN_MOVE_SELF : what);
            if (!at && at.error().code == ENOSPC) return std::unexpected(std::move(at.error()));
            if (!at) { if (now.empty()) return std::unexpected(std::move(at.error())); continue; }
            names[*at] = now;
            if (now.empty()) top_at = *at;
            if (names.size() >= most) return fail(top + " holds more folders than anybody can watch");
            if (static_cast<std::size_t>(std::ranges::count(now, '/')) >= deepest) continue;
            for (const Entry &e : entries(path)) if (e.type == DT_DIR && ours(now, e.name)) open.push_back(below(now, e.name));
        }
        return {};
    }
    void forget(const std::string &folder) {
        for (auto at = names.begin(); at != names.end();) {
            if (at->second != folder && !at->second.starts_with(folder + "/")) { ++at; continue; }
            folders.drop(at->first);
            at = names.erase(at);
        }
    }
    void start_over() {
        for (const auto &[at, name] : names) folders.drop(at);
        names.clear();
        top_at = -1;
        if (auto made = make_folders(top); !made) return loop.fail(Part::plugins, made.error().text);
        if (auto done = watch(""); !done) return loop.fail(Part::plugins, done.error().text);
        shell.say("up", "plugins");
    }
    void hear() {
        auto all = folders.read();
        if (!all) return loop.fail(Part::plugins, all.error().text);
        std::vector<std::string> changed;
        for (const auto &one : *all) {
            if (one.what & IN_Q_OVERFLOW) return start_over();
            const auto at = names.find(one.folder);
            if (at == names.end()) continue;
            // Somebody took the whole folder away. It is made again once he is done.
            if (one.folder == top_at && one.what & (IN_IGNORED | IN_MOVE_SELF)) again = loop.after(Part::plugins, ms(1000), [this] { start_over(); });
            if (one.what & IN_IGNORED) { names.erase(at); continue; }
            if (one.name.empty() || !ours(at->second, one.name)) continue;
            const std::string path = below(at->second, one.name);
            if (const auto id = plugin(path); !std::ranges::contains(changed, id)) changed.emplace_back(id);
            if (!(one.what & IN_ISDIR)) continue;
            if (one.what & (IN_MOVED_FROM | IN_DELETE)) forget(path);
            if (one.what & (IN_MOVED_TO | IN_CREATE)) if (auto done = watch(path); !done) return loop.fail(Part::plugins, done.error().text);
        }
        for (const auto &id : changed) shell.say("plugin", in_quotes(id));
    }
public:
    Plugins(Loop &l, Shell &s, Folders f) : loop(l), shell(s), folders(std::move(f)) {}
    Result<> begin(const Json &order) {
        top = order["folder"].str();
        while (top.size() > 1 && top.ends_with('/')) top.pop_back();
        if (!top.starts_with('/')) return never("the plugins have no folder");
        if (auto made = make_folders(top); !made) return made;
        if (auto done = watch(""); !done) return done;
        heard = loop.when(Part::plugins, folders.end(), POLLIN, [this](short) { hear(); });
        shell.say("up", "plugins");
        return {};
    }
};

template <class T> Started begin(Loop &loop, Shell &shell, const Json &order) {
    auto folders = Folders::open();
    if (!folders) return std::unexpected(std::move(folders.error()));
    auto place = std::make_unique<T>(loop, shell, std::move(*folders));
    if (auto done = place->begin(order); !done) return std::unexpected(std::move(done.error()));
    return place;
}

}

Started watch_input(Loop &loop, Shell &shell, const Json &order) { return begin<Input>(loop, shell, order); }
Started watch_plugins(Loop &loop, Shell &shell, const Json &order) { return begin<Plugins>(loop, shell, order); }

}
