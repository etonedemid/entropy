// Author: etonedemid
#include "pulse.hpp"
#include "places.hpp"
#include <concepts>
#include <entropy/socket.hpp>

using namespace entropy;

namespace keys {
namespace {

enum : std::uint32_t { error = 0, reply = 2, authenticate = 8, set_name = 9, sink_info = 21, source_info = 23, sink_volume = 36, sink_mute = 39, source_mute = 40 };
constexpr std::uint32_t version = 12, nobody = 0xffffffff, longest = 1U << 16U;
constexpr std::size_t frame_head = 20;

// Every value has a letter before it that says its kind; the high byte of a number comes first.
void put_number(std::string &out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(static_cast<unsigned char>(value >> static_cast<unsigned>(shift) & 0xffU));
}
void put(std::string &out, std::uint32_t value) { put_number(out += 'L', value); }
void put(std::string &out, std::string_view text) { ((out += 't') += text) += '\0'; }
// A bool and nothing else: a text in quotes would turn into one without a word.
template <std::same_as<bool> T> void put(std::string &out, T value) { out += value ? '1' : '0'; }

class Reader {
    std::string_view rest;
public:
    explicit Reader(std::string_view from) : rest(from) {}
    std::optional<std::string_view> piece(std::size_t size) {
        if (rest.size() < size) return std::nullopt;
        auto out = rest.substr(0, size);
        rest.remove_prefix(size);
        return out;
    }
    std::optional<std::uint32_t> plain() {
        auto four = piece(4);
        if (!four) return std::nullopt;
        std::uint32_t value = 0;
        for (char c : *four) value = value << 8U | static_cast<unsigned char>(c);
        return value;
    }
    bool is(char kind) { auto one = piece(1); return one && one->front() == kind; }
    std::optional<std::uint32_t> number() { return is('L') ? plain() : std::nullopt; }
    // A text, or none at all, which is "".
    std::optional<std::string> text() {
        auto kind = piece(1);
        if (!kind || (*kind != "t" && *kind != "N")) return std::nullopt;
        if (*kind == "N") return std::string();
        std::size_t end = rest.find('\0');
        if (end == std::string_view::npos) return std::nullopt;
        std::string out(rest.substr(0, end));
        rest.remove_prefix(end + 1);
        return out;
    }
    std::optional<std::uint32_t> count() { auto one = piece(1); return one ? std::optional<std::uint32_t>(static_cast<unsigned char>(one->front())) : std::nullopt; }
};

// Does a settings file of libpulse's name another server?
bool elsewhere() {
    if (std::getenv("PULSE_SERVER") || std::getenv("PULSE_CLIENTCONFIG")) return true;
    std::vector<std::string> files{or_else("XDG_CONFIG_HOME", in_home(".config")) + "/pulse/client.conf", in_home(".pulse/client.conf"), "/etc/pulse/client.conf"};
    for (const auto &name : names_in("/etc/pulse/client.conf.d")) files.push_back("/etc/pulse/client.conf.d/" + name);
    return std::ranges::any_of(files, [](const std::string &file) {
        const std::string text = text_of(file, text_limit);
        return std::ranges::any_of(lines(text), [](std::string_view line) { return trim_left(line).starts_with("default-server"); });
    });
}

}

std::uint32_t Device::peak() const { return volumes.empty() ? 0 : std::ranges::max(volumes); }
long Device::percent() const { return static_cast<long>((std::uint64_t{peak()} * 100 + normal_volume / 2) / normal_volume); }

std::vector<std::uint32_t> volumes_for(long percent, const std::vector<std::uint32_t> &now) {
    const std::uint64_t target = static_cast<std::uint64_t>(std::clamp(percent, 0L, 1000L)) * normal_volume / 100, peak = now.empty() ? 0 : std::ranges::max(now);
    // A silent one has no balance to keep.
    if (!peak) return std::vector(now.size(), static_cast<std::uint32_t>(target));
    std::vector<std::uint32_t> out;
    for (std::uint64_t one : now) out.push_back(static_cast<std::uint32_t>((one * target + peak / 2) / peak));
    return out;
}

std::optional<Device> device_in(std::string_view description) {
    // Number, name, description, samples, channels, owner, volumes, muted; what follows is not asked for.
    Reader in(description);
    Device out;
    auto index = in.number();
    auto name = in.text(), text = in.text();
    if (!index || !name || !text || !in.is('a') || !in.piece(6) || !in.is('m')) return std::nullopt;
    auto map = in.count();
    if (!map || !in.piece(*map) || !in.number() || !in.is('v')) return std::nullopt;
    auto channels = in.count();
    if (!channels || !*channels || *channels > most_channels) return std::nullopt;
    for (std::uint32_t i = 0; i < *channels; ++i) {
        auto one = in.plain();
        if (!one) return std::nullopt;
        out.volumes.push_back(*one);
    }
    auto muted = in.piece(1);
    if (!muted || (*muted != "1" && *muted != "0") || name->empty()) return std::nullopt;
    out.name = std::move(*name), out.muted = *muted == "1";
    return out;
}

Result<> Sound::send(std::uint32_t command, std::string_view body) {
    std::string message;
    put(message, command), put(message, ++number);
    message += body;
    // Its length; then the channel for commands, no place in a stream, no flags.
    std::string whole;
    for (std::uint32_t head : {static_cast<std::uint32_t>(message.size()), nobody, 0U, 0U, 0U}) put_number(whole, head);
    return say(fd, whole += message, deadline);
}

Result<std::string> Sound::answer(std::uint32_t to) {
    std::array<char, 4096> buffer;
    for (;;) {
        // One that sends without a pause never makes us wait, so the clock is looked at here.
        if (deadline.over()) return fail("the sound server does not answer");
        Reader head(rest);
        auto size = head.plain(), channel = head.plain();
        if (size && *size > longest) return fail("the sound server sends more than it may");
        if (size && channel && rest.size() >= frame_head + *size) {
            const std::string body = rest.substr(frame_head, *size);
            rest.erase(0, frame_head + *size);
            if (*channel != nobody) continue;
            Reader in(body);
            auto kind = in.number(), number_of = in.number();
            if (!kind || !number_of) return fail("the sound server sends something else");
            if (*number_of != to) continue;
            if (*kind == reply) return body.substr(10);
            return fail("the sound server refuses" + (*kind == error ? " (" + std::to_string(in.number().value_or(0)) + ")" : std::string()));
        }
        ssize_t n = ::recv(fd.get(), buffer.data(), buffer.size(), 0);
        if (n > 0) { rest.append(buffer.data(), static_cast<std::size_t>(n)); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) return fail("the sound server hung up");
        if (errno != EAGAIN) return failed(errno, "cannot hear the sound server");
        if (!ready(fd, POLLIN, deadline)) return fail("the sound server does not answer");
    }
}

Result<std::string> Sound::ask(std::uint32_t command, std::string_view body) {
    if (auto sent = send(command, body); !sent) return std::unexpected(std::move(sent.error()));
    return answer(number);
}

Result<Sound> Sound::open(const Deadline &deadline) {
    if (elsewhere()) return fail("the sound server is another one");
    std::string folder = environment("PULSE_RUNTIME_PATH");
    auto fd = connect_unix((folder.empty() ? session_folder() + "/pulse" : folder) + "/native", deadline);
    if (!fd) return std::unexpected(std::move(fd.error()));
    Sound out(std::move(*fd), deadline);
    // The secret that servers wanted once. PipeWire looks at who we are; one that insists refuses, and pactl knows where the secret is.
    std::string who;
    put(who, version), put_number(who += 'x', 256), who.append(256, '\0');
    if (auto in = out.ask(authenticate, who); !in) return std::unexpected(std::move(in.error()));
    std::string name;
    put(name, "Entropy");
    if (auto in = out.ask(set_name, name); !in) return std::unexpected(std::move(in.error()));
    return out;
}

Result<Device> Sound::usual(Kind kind) {
    std::string body;
    put(body, nobody), put(body, kind == Kind::output ? "@DEFAULT_SINK@" : "@DEFAULT_SOURCE@");
    auto said = ask(kind == Kind::output ? sink_info : source_info, body);
    if (!said) return std::unexpected(std::move(said.error()));
    auto device = device_in(*said);
    if (!device) return fail("the sound server describes it in another way");
    return std::move(*device);
}

Result<> Sound::set_volume(const std::string &output, const std::vector<std::uint32_t> &volumes, bool sound_too) {
    std::string body;
    put(body, nobody), put(body, output);
    (body += 'v') += static_cast<char>(static_cast<unsigned char>(volumes.size()));
    for (auto one : volumes) put_number(body, one);
    if (auto sent = send(sink_volume, body); !sent) return sent;
    const std::uint32_t first = number;
    // Both at once: they are done in this order, and the second need not wait until we have heard of the first.
    if (sound_too) {
        std::string loud;
        put(loud, nobody), put(loud, output), put(loud, false);
        if (auto sent = send(sink_mute, loud); !sent) return sent;
    }
    for (std::uint32_t one = first; one <= number; ++one)
        if (auto done = answer(one); !done) return std::unexpected(std::move(done.error()));
    return {};
}

Result<> Sound::mute(Kind kind, const std::string &name, bool on) {
    std::string body;
    put(body, nobody), put(body, name), put(body, on);
    auto done = ask(kind == Kind::output ? sink_mute : source_mute, body);
    return done ? Result<>() : std::unexpected(std::move(done.error()));
}

}
