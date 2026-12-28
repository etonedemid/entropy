// Author: etonedemid
#include "sound.hpp"
#include "feed.hpp"
#include <entropy/socket.hpp>
#include <entropy/text.hpp>
#include <sys/inotify.h>

using namespace entropy;

namespace feed {
namespace sound {

std::optional<std::string_view> Reader::piece(std::size_t size) {
    if (rest.size() < size) return std::nullopt;
    const auto out = rest.substr(0, size);
    rest.remove_prefix(size);
    return out;
}
std::optional<std::uint32_t> Reader::plain() {
    const auto four = piece(4);
    if (!four) return std::nullopt;
    std::uint32_t value = 0;
    for (char c : *four) value = value << 8U | static_cast<unsigned char>(c);
    return value;
}
bool Reader::is(char kind) {
    if (!rest.starts_with(kind)) return false;
    rest.remove_prefix(1);
    return true;
}
std::optional<std::uint32_t> Reader::count() {
    const auto one = piece(1);
    return one ? std::optional<std::uint32_t>(static_cast<unsigned char>(one->front())) : std::nullopt;
}
std::optional<std::string> Reader::text() {
    if (is('N')) return std::string();
    if (!is('t')) return std::nullopt;
    const std::size_t end = rest.find('\0');
    if (end == std::string_view::npos) return std::nullopt;
    std::string out(rest.substr(0, end));
    rest.remove_prefix(end + 1);
    return out;
}
bool Reader::skip_list() {
    if (!is('P')) return false;
    while (!is('N')) {
        const auto name = text();
        const auto size = name ? number() : std::nullopt;
        if (!size || !is('x')) return false;
        const auto inner = plain();
        if (inner != size || !piece(*size)) return false;
    }
    return true;
}

void put_number(std::string &out, std::uint32_t value) {
    for (unsigned shift = 32; shift;) out += static_cast<char>(static_cast<unsigned char>(value >> (shift -= 8) & 0xffU));
}
void put(std::string &out, std::uint32_t value) { put_number(out += 'L', value); }

std::string framed(std::uint32_t command, std::uint32_t number, std::string_view body) {
    std::string message, whole;
    put(message, command), put(message, number);
    message += body;
    // Its length; then the channel for commands, no place in a stream, no flags.
    for (std::uint32_t head : {static_cast<std::uint32_t>(message.size()), nobody, 0U, 0U, 0U}) put_number(whole, head);
    return whole += message;
}

Cut cut(std::string_view bytes, Frame &out) {
    Reader head(bytes);
    const auto size = head.plain(), channel = head.plain();
    if (!size || !channel) return Cut::more;
    if (*size > longest) return Cut::broken;
    if (bytes.size() < frame_head + *size) return Cut::more;
    out = {*channel, 0, 0, {}, frame_head + *size};
    if (*channel != nobody) return Cut::whole;      // sound itself: there is none for us
    const std::string_view message = bytes.substr(frame_head, *size);
    Reader body(message);
    const auto command = body.number(), number = body.number();
    if (!command || !number) return Cut::broken;
    out.command = *command, out.number = *number, out.body = message.substr(10);
    return Cut::whole;
}

std::optional<std::vector<Sink>> sinks_in(std::string_view body, std::uint32_t v) {
    Reader in(body);
    std::vector<Sink> out;
    // In this order: number, name, description, samples, channels, module, volumes, muted, its monitor (number, name), delay, driver,
    // flags; names and values, wanted delay; full volume, state, steps, card; the ports and the one in use; formats.
    while (!in.empty()) {
        Sink one;
        if (out.size() >= 1024 || !in.number()) return std::nullopt;
        auto name = in.text();
        if (!name || !in.text() || !in.skip('a', 6) || !in.is('m')) return std::nullopt;
        one.name = *std::move(name);
        const auto channels = in.count();
        if (!channels || !in.piece(*channels) || !in.number() || !in.is('v')) return std::nullopt;
        const auto volumes = in.count();
        if (!volumes || !in.piece(std::size_t{*volumes} * 4) || !(in.is('1') || in.is('0'))) return std::nullopt;
        if (!in.number() || !in.text() || !in.skip('U', 8) || !in.text() || !in.number()) return std::nullopt;
        if (v >= 13 && !(in.skip_list() && in.skip('U', 8))) return std::nullopt;
        if (v >= 15 && !(in.skip('V', 4) && in.number() && in.number() && in.number())) return std::nullopt;
        if (v >= 16) {
            const auto ports = in.number();
            if (!ports || *ports > 1024) return std::nullopt;
            for (std::uint32_t i = 0; i < *ports; ++i) {
                auto port = in.text(), description = in.text();
                if (!port || !description || !in.number() || (v >= 24 && !in.number())) return std::nullopt;
                std::uint32_t type = 0;
                if (v >= 34) {
                    const auto group = in.text();
                    const auto number = group ? in.number() : std::nullopt;
                    if (!number) return std::nullopt;
                    type = *number;
                }
                one.ports.push_back({*std::move(port), *std::move(description), type});
            }
            auto active = in.text();
            if (!active) return std::nullopt;
            one.port = *std::move(active);
        }
        if (v >= 21) {
            if (!in.is('B')) return std::nullopt;
            const auto formats = in.count();
            if (!formats) return std::nullopt;
            for (std::uint32_t i = 0; i < *formats; ++i) if (!in.is('f') || !in.skip('B', 1) || !in.skip_list()) return std::nullopt;
        }
        out.push_back(std::move(one));
    }
    return out;
}

std::string json_of(const std::vector<Sink> &sinks) {
    // pactl's own names for the kinds of ports.
    constexpr auto kinds = std::to_array<std::string_view>({"Unknown", "Aux", "Speaker", "Headphones", "Line", "Mic", "Headset", "Handset", "Earpiece", "SPDIF", "HDMI", "TV",
        "Radio", "Video", "USB", "Bluetooth", "Portable", "Handsfree", "Car", "HiFi", "Phone", "Network", "Analog"});
    std::string out = "[";
    for (const Sink &one : sinks) {
        // The shell asks for no other.
        if (one.port.empty()) continue;
        if (out.size() > 1) out += ',';
        out += "{\"name\":" + in_quotes(one.name) + ",\"active_port\":" + in_quotes(one.port) + ",\"ports\":[";
        for (std::string_view between; const Port &p : one.ports) {
            const std::string type = p.type < kinds.size() ? std::string(kinds.at(p.type)) : "Unknown-" + std::to_string(p.type);
            ((out += between) += "{\"name\":") += in_quotes(p.name) + ",\"description\":" + in_quotes(p.description) + ",\"type\":" + in_quotes(type) + "}";
            between = ",";
        }
        out += "]}";
    }
    return out += ']';
}

}

namespace {

using namespace sound;

// Where the server listens; "" when a setting of libpulse's names one that is not on this computer.
std::string server() {
    const std::string named = environment("PULSE_SERVER");
    if (named.starts_with("unix:/")) return named.substr(5);
    if (named.starts_with('/')) return named;
    if (!named.empty() || !environment("PULSE_CLIENTCONFIG").empty()) return {};
    const std::string home = environment("HOME"), mine = environment("XDG_CONFIG_HOME");
    std::vector<std::string> files{(mine.empty() ? home + "/.config" : mine) + "/pulse/client.conf", home + "/.pulse/client.conf", "/etc/pulse/client.conf"};
    for (const Entry &e : entries("/etc/pulse/client.conf.d")) files.push_back("/etc/pulse/client.conf.d/" + e.name);
    for (const auto &file : files) {
        const std::string text = text_of(file, 1U << 20U);
        if (std::ranges::any_of(lines(text), [](std::string_view line) { return trim_left(line).starts_with("default-server"); })) return {};
    }
    if (const std::string folder = environment("PULSE_RUNTIME_PATH"); !folder.empty()) return folder + "/native";
    const std::string folder = environment("XDG_RUNTIME_DIR");
    return (folder.empty() ? "/run/user/" + std::to_string(::getuid()) : folder) + "/pulse/native";
}

// Hears of every change of an output, an input or a card, and lists the outputs' ports again when they may be others. A server that
// goes is waited for: a moment after it hung up it may be there again, and one that is not leaves no socket, which the kernel tells of.
class Sound final : public Place {
    Loop &loop;
    Shell &shell;
    std::string path;
    Fd fd;
    std::string in, out, told;
    std::uint32_t speaks = version, number = 0, ready_at = 0, asked = 0;     // our last request; the one that ends the greeting; the list under way
    bool there = false, stale = false;
    int quick = 0, tries = 5;
    std::chrono::steady_clock::time_point since;
    Loop::Watch heard, room, place;
    Loop::Timer refresh, patience, retry;
    std::optional<Folders> folders;

    std::uint32_t send(std::uint32_t command, std::string_view body = {}) {
        out += framed(command, ++number, body);
        flush();
        return number;
    }
    void flush() {
        while (!out.empty()) {
            const ssize_t n = ::send(fd.get(), out.data(), out.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) {
                if (!room) room = loop.when(Part::sound, fd.get(), POLLOUT, [this](short) { room.reset(); flush(); });
                return;
            }
            if (n < 0) return;      // it hung up: the other direction says so too
            out.erase(0, static_cast<std::size_t>(n));
        }
    }
    void hang_up() {
        for (Loop::Watch *w : {&heard, &room, &place}) w->reset();
        for (Loop::Timer *t : {&refresh, &patience, &retry}) t->reset();
        folders.reset(), fd.reset(), in.clear(), out.clear(), told.clear();
        asked = ready_at = number = 0, stale = false;
        if (std::exchange(there, false)) shell.say("down", "sound");
    }
    // As the shell did it with pactl: two seconds, and longer for one that hangs up at once every time.
    void lost() {
        const bool soon = !there || std::chrono::steady_clock::now() - since < ms(1000);
        hang_up();
        quick = soon ? std::min(quick + 1, 20) : 0;
        retry = loop.after(Part::sound, std::min(ms(60000), ms(2000) * (1 << std::clamp(quick - 4, 0, 5))), [this] { call(); });
    }
    // Nobody listens there. Its folder tells when that changes; where there is no folder yet, the one above.
    void wait_for_it() {
        hang_up();
        auto made = Folders::open();
        if (!made) return loop.fail(Part::sound, made.error().text);
        folders = std::move(*made);
        const std::string folder(folder_of(path)), above(folder_of(folder));
        constexpr std::uint32_t what = IN_CREATE | IN_MOVED_TO | IN_ATTRIB;
        const bool near = folders->add(folder, what | IN_DELETE_SELF).has_value();
        if (!near) if (auto far = folders->add(above, what); !far) return loop.fail(Part::sound, far.error().text);
        place = loop.when(Part::sound, folders->end(), POLLIN, [this, name = std::string(base_name(near ? path : folder))](short) {
            const auto all = folders->read();
            if (!all) return loop.fail(Part::sound, all.error().text);
            for (const auto &one : *all) if (one.name == name || one.what & (IN_DELETE_SELF | IN_IGNORED | IN_Q_OVERFLOW)) { tries = 5; return call(); }
        });
        // It may have come while we looked away; and one that has its name already may still be about to listen.
        if ((near ? exists(path) : is_folder(folder)) && tries > 0) --tries, retry = loop.after(Part::sound, ms(1000), [this] { call(); });
    }

    void call() {
        hang_up();
        auto made = connect_unix(path, Deadline(ms(0)));
        if (!made && (made.error().code == ENOENT || made.error().code == ECONNREFUSED || made.error().code == ENOTDIR)) return wait_for_it();
        if (!made) return lost();
        fd = std::move(*made);
        heard = loop.when(Part::sound, fd.get(), POLLIN, [this](short) { hear(); });
        // The secret that servers wanted once: PipeWire looks at who we are.
        std::string who, name;
        put(who, version), put_number(who += 'x', 256), who.append(256, '\0');
        send(word::authenticate, who);
        name += 'P';
        for (const auto &[key, value] : {std::pair<std::string_view, std::string_view>{"application.name", "Entropy"}, {"application.process.binary", "entropy-feed"}}) {
            ((name += 't') += key) += '\0';
            const auto size = static_cast<std::uint32_t>(value.size() + 1);
            put(name, size), put_number(name += 'x', size);
            (name += value) += '\0';
        }
        send(word::set_name, name += 'N');
        std::string facilities;
        put(facilities, 1U | 2U | 0x200U);      // outputs, inputs, cards
        ready_at = send(word::subscribe, facilities);
        patience = loop.after(Part::sound, ms(5000), [this] { lost(); });
    }
    void hear() {
        std::array<char, 1U << 16U> buffer;
        const ssize_t n = ::recv(fd.get(), buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        if (n <= 0) return lost();
        in.append(buffer.data(), static_cast<std::size_t>(n));
        std::size_t done = 0;
        bool source = false, others = false;
        while (true) {
            Frame one;
            const Cut how = cut(std::string_view(in).substr(done), one);
            if (how == Cut::broken) return lost();
            if (how == Cut::more) break;
            done += one.size;
            if (one.channel != nobody) continue;
            if (one.command == word::event) {
                const auto what = Reader(one.body).number();
                const std::uint32_t about = what.value_or(0) & 0xfU;
                if (what && about == 1) source = true;
                if (what && (about == 0 || about == 9)) others = true;
            } else if (one.command == word::error) return lost();
            else if (one.command == word::reply && !answered(one.number, one.body)) return lost();
        }
        in.erase(0, done);
        if (source) shell.say("source");
        if (others) look_again();
    }
    void look_again() {
        if (asked) { stale = true; return; }        // it is being read, and may be old already
        refresh = loop.after(Part::sound, ms(150), [this] {
            asked = send(word::list_sinks);
            patience = loop.after(Part::sound, ms(5000), [this] { lost(); });
        });
    }
    bool answered(std::uint32_t to, std::string_view body) {
        if (to == 1) {
            const auto theirs = Reader(body).number();
            if (!theirs) return false;
            speaks = std::min(version, *theirs & 0xffffU);
        } else if (to == ready_at) {
            patience.reset();
            there = true, tries = 5, since = std::chrono::steady_clock::now();
            shell.say("up", "sound");
            look_again();
        } else if (asked && to == asked) {
            patience.reset();
            asked = 0;
            const auto sinks = sinks_in(body, speaks);
            if (!sinks) return false;
            if (std::string now = json_of(*sinks); now != told) shell.say("ports", now), told = std::move(now);
            if (std::exchange(stale, false)) look_again();
        }
        return true;
    }
public:
    Sound(Loop &l, Shell &s, std::string at) : loop(l), shell(s), path(std::move(at)) {}
    void begin() { call(); }
};

}

Started watch_sound(Loop &loop, Shell &shell, const Json &) {
    std::string at = server();
    if (at.empty()) return never("the sound server is another one");
    auto place = std::make_unique<Sound>(loop, shell, std::move(at));
    place->begin();
    return place;
}

}
