// Author: etonedemid
#include "screens.hpp"
#include <fcntl.h>
#include <sys/mman.h>

using namespace entropy;

namespace capture {

// -- memory
Result<Memory> Memory::of(std::size_t size) {
    Memory out;
    out.file = Fd(::memfd_create("entropy-capture", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (!out.file || ::ftruncate(out.file.get(), static_cast<off_t>(size))) return failed(errno, "there is no memory for a picture");
    (void)::fcntl(out.file.get(), F_ADD_SEALS, F_SEAL_SHRINK);      // so the compositor need not fear that it goes
    void *at = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, out.file.get(), 0);
    if (at == MAP_FAILED) return failed(errno, "there is no memory for a picture");
    out.all = {static_cast<std::uint8_t *>(at), size};
    return out;
}
void Memory::drop() {
    if (!all.empty()) ::munmap(all.data(), all.size());
    all = {};
}
std::span<std::uint32_t> Memory::pixels() const { return {reinterpret_cast<std::uint32_t *>(all.data()), all.size() / 4}; }

const Format *best(std::span<const std::uint32_t> offered) {
    auto at = std::ranges::find_if(formats, [&](const Format &f) { return std::ranges::find(offered, f.code) != offered.end(); });
    return at == formats.end() ? nullptr : &*at;
}

// -- what there is
Object Desk::bind(const std::string &kind, std::uint32_t version, Wire::Heard heard) {
    if (auto at = bound.find(kind); at != bound.end()) return at->second;
    auto found = kinds.find(kind);
    if (found == kinds.end()) return 0;
    const Object made = wire.make(std::move(heard));
    wire.ask(registry, protocol::wl_registry::bind, found->second.number, kind, std::min(version, found->second.version), made);
    return bound[kind] = made;
}

void Desk::add_screen(std::uint32_t number, std::uint32_t version) {
    Screen &s = screens.emplace_back();
    s.number = number;
    s.output = wire.make([&s](unsigned what, Words &w) {
        using enum protocol::wl_output::Say;
        if (what == geometry) {
            s.place.x = w.whole(), s.place.y = w.whole();
            (void)w.whole(), (void)w.whole(), (void)w.whole(), (void)w.text(), (void)w.text();
            s.transform = w.whole() & 7;
        } else if (what == mode) {
            const bool current = w.number() & 1U;
            const int width = w.whole(), height = w.whole();
            if (current) s.mode_width = width, s.mode_height = height;
        } else if (what == scale) s.scale = std::clamp(w.whole(), 1, 64);
        else if (what == name) s.name = w.text();
    });
    wire.ask(registry, protocol::wl_registry::bind, number, "wl_output", std::min(version, 4U), s.output);
}

Result<> Desk::begin(const Deadline &deadline, bool with_screens) {
    registry = wire.make([this](unsigned what, Words &w) {
        const std::uint32_t number = w.number();
        if (what == protocol::wl_registry::global) {
            std::string kind(w.text());
            const std::uint32_t version = w.number();
            // One that comes later shows itself as it is.
            if (kind == "wl_output") { if (!begun && outputs.size() < 64) outputs.emplace_back(number, version); }
            else if (kinds.size() < 1000) kinds.try_emplace(std::move(kind), Kind{number, version});
        } else for (auto &s : screens)
            if (s.number == number && !std::exchange(s.gone, true) && screen_gone) screen_gone(s);
    });
    wire.ask(1, protocol::wl_display::get_registry, registry);
    if (auto done = wire.round(deadline); !done) return done;
    begun = true;
    if (Object notifier = bind("hyprland_lock_notifier_v1", 1)) {
        const Object notice = wire.make([this](unsigned what, Words &) {
            locked = what == protocol::hyprland_lock_notification_v1::locked;
            if (lock_changed) lock_changed();
        });
        wire.ask(notifier, protocol::hyprland_lock_notifier_v1::get_lock_notification, notice);
    }
    if (with_screens) {
        for (auto [number, version] : outputs) add_screen(number, version);
        if (Object manager = bind("zxdg_output_manager_v1", 3))
            for (auto &s : screens) {
                s.about = wire.make([&s](unsigned what, Words &w) {
                    if (what == protocol::zxdg_output_v1::logical_position) s.place.x = w.whole(), s.place.y = w.whole();
                    else if (what == protocol::zxdg_output_v1::logical_size) s.place.w = w.whole(), s.place.h = w.whole();
                });
                wire.ask(manager, protocol::zxdg_output_manager_v1::get_xdg_output, s.about, s.output);
            }
        (void)bind("wl_shm", 1, [this](unsigned, Words &w) { if (shown.size() < 1000) shown.push_back(w.number()); });
    }
    if (auto done = wire.round(deadline); !done) return done;
    for (auto &s : screens) {
        if (s.place.empty() && s.mode_width > 0 && s.mode_height > 0) {
            s.place.w = (sideways(s.transform) ? s.mode_height : s.mode_width) / s.scale;
            s.place.h = (sideways(s.transform) ? s.mode_width : s.mode_height) / s.scale;
        }
        if (!sane(s.place)) s.gone = true;
    }
    return {};
}

// -- the picture
struct Desk::Taking {
    enum State : std::uint8_t { waiting, copying, done, failed } state = waiting;
    Wire &wire;
    Screen &screen;
    Shot shot{};
    Object session = 0, frame = 0;
    std::vector<std::uint32_t> offered{};
    int tries = 0;
    Taking(Wire &on, Screen &s) : wire(on), screen(s) {}
    Taking(const Taking &) = delete;
    Taking &operator=(const Taking &) = delete;
    ~Taking() { forget(); }
    void forget() { wire.forget(frame), wire.forget(session); }     // whatever is still said about it finds nobody
    [[nodiscard]] bool over() const { return state == done || state == failed; }
};

Object Desk::buffer(const Memory &memory, int width, int height, int stride, std::uint32_t format, Wire::Heard heard) {
    const Object shm = bind("wl_shm", 1), pool = wire.make(), made = wire.make(std::move(heard));
    wire.ask(shm, protocol::wl_shm::create_pool, pool, memory.fd(), static_cast<std::int32_t>(memory.bytes().size()));
    wire.ask(pool, protocol::wl_shm_pool::create_buffer, made, 0, width, height, stride, format);
    wire.ask(pool, protocol::wl_shm_pool::destroy);
    return made;
}

// Memory for one, as large as it is said to be. False when no such picture can be.
bool Desk::begin_copy(Taking &t) {
    Shot &shot = t.shot;
    if (shot.width <= 0 || shot.height <= 0 || shot.width > 32768 || shot.height > 32768 || !shot.format) return false;
    if (shot.stride <= 0) shot.stride = (shot.width * shot.format->size + 3) / 4 * 4;
    if (shot.stride < shot.width * shot.format->size || shot.stride > (1 << 20)) return false;
    const auto size = static_cast<std::size_t>(shot.stride) * static_cast<std::size_t>(shot.height);
    if (size > 1U << 30U) return false;
    auto memory = Memory::of(size);
    if (!memory) return false;
    shot.memory = std::move(*memory);
    t.state = Taking::copying;
    return true;
}

// ext-image-copy-capture: the way of today.
void Desk::take_new(Taking &t) {
    using session_ask = protocol::ext_image_copy_capture_session_v1::Ask;
    const Object sources = bind("ext_output_image_capture_source_manager_v1", 1), copies = bind("ext_image_copy_capture_manager_v1", 1), source = wire.make();
    wire.ask(sources, protocol::ext_output_image_capture_source_manager_v1::create_source, source, t.screen.output);
    auto copy = [this, &t] {
        using frame_ask = protocol::ext_image_copy_capture_frame_v1::Ask;
        using frame_say = protocol::ext_image_copy_capture_frame_v1::Say;
        t.shot.format = best(t.offered);
        t.shot.stride = 0;
        if (++t.tries > 3 || !begin_copy(t)) { t.state = Taking::failed; return; }
        const Object into = buffer(t.shot.memory, t.shot.width, t.shot.height, t.shot.stride, t.shot.format->code);
        t.frame = wire.make([this, &t](unsigned what, Words &w) {
            if (what == frame_say::transform) t.shot.transform = w.whole() & 7;
            // Only what we asked for can be ready: before that there is no memory with a picture in it.
            else if (what == frame_say::ready && t.state == Taking::copying) t.state = Taking::done;
            else if (what == frame_say::failed) {
                // 1: the screen has another size by now, and says which.
                const bool again = w.number() == 1 && t.tries < 3;
                t.state = again ? Taking::waiting : Taking::failed;
                if (!again) return;
                wire.ask(t.frame, frame_ask::destroy), wire.ask(t.session, session_ask::destroy);
                t.forget();
                take_new(t);
            }
        });
        wire.ask(t.session, session_ask::create_frame, t.frame);
        wire.ask(t.frame, frame_ask::attach_buffer, into);
        wire.ask(t.frame, frame_ask::damage_buffer, 0, 0, t.shot.width, t.shot.height);
        wire.ask(t.frame, frame_ask::capture);
    };
    t.offered.clear();
    t.session = wire.make([&t, copy](unsigned what, Words &w) {
        using say = protocol::ext_image_copy_capture_session_v1::Say;
        if (t.state != Taking::waiting) return;
        if (what == say::buffer_size) t.shot.width = w.whole(), t.shot.height = w.whole();
        else if (what == say::shm_format && t.offered.size() < 100) t.offered.push_back(w.number());
        else if (what == say::done) copy();
        else if (what == say::stopped) t.state = Taking::failed;
    });
    // Without a pointer in it.
    wire.ask(copies, protocol::ext_image_copy_capture_manager_v1::create_session, t.session, source, 0U);
    wire.ask(source, protocol::ext_image_capture_source_v1::destroy);
}

// wlr-screencopy: before that.
void Desk::take_old(Taking &t) {
    using ask = protocol::zwlr_screencopy_frame_v1::Ask;
    using say = protocol::zwlr_screencopy_frame_v1::Say;
    const std::string kind = "zwlr_screencopy_manager_v1";
    const bool says_when = kinds.at(kind).version >= 3;     // that it has said all it offers
    const Object manager = bind(kind, 3);
    auto copy = [this, &t] {
        if (!begin_copy(t)) { t.state = Taking::failed; return; }
        wire.ask(t.frame, ask::copy, buffer(t.shot.memory, t.shot.width, t.shot.height, t.shot.stride, t.shot.format->code));
    };
    // The picture comes turned, as the screen has it; Hyprland alone puts it upright first.
    t.shot.transform = has("hyprland_lock_notifier_v1") ? 0 : t.screen.transform;
    t.frame = wire.make([&t, copy, says_when](unsigned what, Words &w) {
        if (what == say::buffer && t.state == Taking::waiting) {
            const std::array offered{w.number()};
            if (const Format *format = best(offered)) t.shot.format = format, t.shot.width = w.whole(), t.shot.height = w.whole(), t.shot.stride = w.whole();
            if (!says_when) copy();
        } else if (what == say::buffer_done && t.state == Taking::waiting) copy();
        else if (what == say::flags) t.shot.upside_down = w.number() & 1U;
        else if (what == say::ready && t.state == Taking::copying) t.state = Taking::done;
        else if (what == say::failed) t.state = Taking::failed;
    });
    wire.ask(manager, protocol::zwlr_screencopy_manager_v1::capture_output, t.frame, 0, t.screen.output);
}

namespace {
// Some compositors draw from below.
void stand(Shot &shot) {
    const auto all = shot.memory.bytes();
    const auto stride = static_cast<std::size_t>(shot.stride), height = static_cast<std::size_t>(shot.height);
    for (std::size_t y = 0; y < height / 2; ++y) std::ranges::swap_ranges(all.subspan(y * stride, stride), all.subspan((height - 1 - y) * stride, stride));
    shot.upside_down = false;
}
}

Result<> Desk::take(const Deadline &deadline) {
    const bool now = has("ext_image_copy_capture_manager_v1") && has("ext_output_image_capture_source_manager_v1") && environment("ENTROPY_CAPTURE_WAY") != "old";
    if (!now && !has("zwlr_screencopy_manager_v1")) return fail("the compositor gives no pictures of its screens");
    if (!has("wl_shm")) return fail("the compositor shares no memory");
    std::list<Taking> all;
    for (auto &s : screens)
        if (!s.gone && !s.asleep) now ? take_new(all.emplace_back(wire, s)) : take_old(all.emplace_back(wire, s));
    auto count = [&all](auto what) { return std::ranges::count_if(all, what); };
    // One that is switched off never gives a picture. Once the first is there, the others have little time left.
    std::optional<Deadline> late;
    while (count([](const Taking &t) { return !t.over() && !t.screen.gone; })) {
        const bool some = count([](const Taking &t) { return t.state == Taking::done; }) > 0;
        if (some && !late) late.emplace(std::chrono::milliseconds(400));
        if (deadline.over() || (late && late->over())) break;
        auto more = wire.turn(late ? *late : deadline);
        if (!more) return std::unexpected(std::move(more.error()));
    }
    for (auto &t : all) {
        if (t.state != Taking::done || t.screen.gone) continue;
        if (t.shot.upside_down) stand(t.shot);
        t.screen.shot = std::move(t.shot);
    }
    if (std::ranges::none_of(screens, [](const Screen &s) { return s.shot.has_value(); })) return fail("no screen gave a picture");
    return {};
}

}
