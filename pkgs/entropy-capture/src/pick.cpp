// Author: etonedemid
#include "pick.hpp"
#include "places.hpp"
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>

using namespace entropy;

namespace capture {
namespace {

// Two sessions, one inside the other, share a folder: each has its own.
std::string path_of(std::string_view what) {
    const std::string display = or_else("WAYLAND_DISPLAY", "wayland-0");
    return session_folder() + "/entropy-capture-" + std::string(base_name(display)) + "." + std::string(what);
}

Result<sockaddr_un> address_of(const std::string &path) {
    sockaddr_un out{};
    out.sun_family = AF_UNIX;
    const std::span room(out.sun_path);
    if (path.size() >= room.size()) return fail("no socket can have this name: " + path);
    std::ranges::copy(path, room.begin());
    return out;
}

// The one that picks holds this lock, and hears its scripts here.
class Turn {
    Fd lock;
    std::string path;
public:
    Fd control;
    static Result<std::optional<Turn>> take() {
        Turn t;
        t.lock = Fd(open_raw(AT_FDCWD, path_of("lock"), O_RDWR | O_CREAT | O_NOFOLLOW, 0600));
        if (!t.lock) return failed(errno, "cannot open the lock", path_of("lock"));
        if (::flock(t.lock.get(), LOCK_EX | LOCK_NB)) return std::nullopt;
        const std::string where = path_of("sock");
        auto address = address_of(where);
        if (!address) return std::unexpected(std::move(address.error()));
        t.control = Fd(::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        ::unlink(where.c_str());
        if (!t.control || ::bind(t.control.get(), reinterpret_cast<const sockaddr *>(&*address), sizeof *address)) return failed(errno, "cannot listen at", where);
        t.path = where;
        return t;
    }
    Turn(Turn &&from) noexcept : lock(std::move(from.lock)), path(std::exchange(from.path, {})), control(std::move(from.control)) {}
    Turn &operator=(Turn &&) = delete;
    Turn(const Turn &) = delete;
    Turn &operator=(const Turn &) = delete;
    ~Turn() { if (!path.empty()) ::unlink(path.c_str()); }      // while we still have the lock: it is ours
private:
    Turn() = default;
};

Result<Json> answer(Result<Fd> &asked) {
    if (!asked) return std::unexpected(std::move(asked.error()));
    auto text = listen_to(*asked, Deadline(std::chrono::seconds(1)), 0, 4U << 20U);
    if (!text) return std::unexpected(std::move(text.error()));
    auto json = Json::parse(*text);
    if (!json) return fail("Hyprland's answer makes no sense");
    return std::move(*json);
}
}

bool tell(std::string_view word) {
    auto address = address_of(path_of("sock"));
    const Fd fd(::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!address || !fd) return false;
    return ::sendto(fd.get(), word.data(), word.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr *>(&*address), sizeof *address) >= 0;
}

Result<Desktop> desktop() {
    auto asked = hyprland_send("j/monitors");
    auto monitors = answer(asked);
    if (!monitors) return std::unexpected(std::move(monitors.error()));
    return desktop_of(Json::array(), *monitors);
}

Result<std::optional<Taken>> take(Mode mode, bool fullscreen, const While &wait) {
    std::optional<Turn> turn;
    if (!fullscreen) {
        auto mine = Turn::take();
        if (!mine) return std::unexpected(std::move(mine.error()));
        if (!*mine) return std::nullopt;
        turn.emplace(std::move(**mine));
    }
    // Both asked before we wait for either: they work on it while we get ready.
    auto clients = fullscreen ? Result<Fd>(fail("not needed")) : hyprland_send("j/clients");
    auto monitors = hyprland_send("j/monitors");
    auto cursor = fullscreen ? Result<Fd>(fail("not needed")) : hyprland_send("j/cursorpos");
    const Deadline deadline(std::chrono::seconds(4));
    auto wire = Wire::open(deadline);
    if (!wire) return std::unexpected(std::move(wire.error()));
    Taken out{std::make_unique<Desk>(std::move(*wire)), {}};
    Desk &desk = *out.desk;
    if (auto done = desk.begin(deadline); !done) return std::unexpected(std::move(done.error()));
    if (desk.locked) return std::nullopt;
    if (!fullscreen && !desk.has("wl_seat")) return fail("there is neither a pointer nor a keyboard to pick with");

    // Without Hyprland's answer there are still the screens.
    Desktop around;
    if (auto places = answer(monitors); places && !places->items.empty()) {
        auto windows = answer(clients);
        around = desktop_of(windows ? *windows : Json::array(), *places);
        for (auto &s : desk.screens) {
            auto known = std::ranges::find(around.monitors, s.name, &Monitor::name);
            if (known == around.monitors.end()) s.gone = true;          // it mirrors another one
            else s.asleep = known->asleep;
        }
    }
    auto focused = std::ranges::find(around.monitors, true, &Monitor::focused);
    if (fullscreen)
        for (bool found = false; auto &s : desk.screens) {
            const bool this_one = !s.gone && !found && (focused == around.monitors.end() || focused->name == s.name);
            if (!this_one) s.asleep = true;
            else found = true;
        }

    std::optional<Show> show;
    if (!fullscreen) show.emplace(desk, mode), show->prepare();
    if (auto done = desk.take(deadline); !done) return std::unexpected(std::move(done.error()));
    if (desk.locked) return std::nullopt;

    std::vector<Target> screens;
    std::size_t focus = 0;
    for (const auto &s : desk.screens) {
        if (!s.shot || s.gone) continue;
        if (focused != around.monitors.end() && focused->name == s.name) focus = screens.size();
        screens.push_back({s.place, s.name, false});
    }
    if (fullscreen) {
        if (screens.empty()) return fail("no screen gave a picture");
        out.choice = {.place = screens.at(focus).place, .from = {}, .to = {}, .name = screens.at(focus).name, .screen = true};
        return out;
    }
    Picker picker(mode, around.windows, screens, focus);
    // Until it moves, the compositor does not say where the pointer is.
    if (auto at = answer(cursor); at && (*at)["x"].type == Json::Number)
        if (const Point p{(*at)["x"].num(), (*at)["y"].num()}; std::ranges::any_of(screens, [&](const Target &s) { return s.place.has(p); })) picker.move(p);
    auto picked = show->pick(picker, turn->control);
    if (!picked) return std::unexpected(std::move(picked.error()));
    if (!*picked) return std::nullopt;
    out.choice = std::move(**picked);
    if (wait) wait(*show, out);
    show->close();
    return out;
}

}
