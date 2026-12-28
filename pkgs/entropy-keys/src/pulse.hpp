// Author: etonedemid
// The sound server, as pactl speaks to it: PulseAudio's protocol, which PipeWire answers too. libpulse needs 3 ms to start; this is one
// connection for all of a key press. We say that we speak version 12, the last one with short answers; each server still knows it.
#pragma once
#include <cstdint>
#include <entropy/error.hpp>
#include <entropy/owned.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace keys {

inline constexpr std::uint32_t normal_volume = 65536, most_channels = 32;

struct Device {
    std::string name;
    std::vector<std::uint32_t> volumes;
    bool muted = false;
    [[nodiscard]] std::uint32_t peak() const;
    // Of the loudest channel, as pactl prints it.
    [[nodiscard]] long percent() const;
};
// The volumes for so many percent, with the balance that the channels have now.
std::vector<std::uint32_t> volumes_for(long percent, const std::vector<std::uint32_t> &now);
// A sink or a source as the server describes it. Nothing for a description that breaks off.
std::optional<Device> device_in(std::string_view description);

class Sound {
    entropy::Fd fd;
    entropy::Deadline deadline;
    std::string rest;
    std::uint32_t number = 0;
    Sound(entropy::Fd from, const entropy::Deadline &until) : fd(std::move(from)), deadline(until) {}
    entropy::Result<> send(std::uint32_t command, std::string_view body);
    entropy::Result<std::string> answer(std::uint32_t to);
    entropy::Result<std::string> ask(std::uint32_t command, std::string_view body);
public:
    enum class Kind : unsigned char { output, input };
    // Fails also where only libpulse knows the way: a server of another name, or on another computer.
    static entropy::Result<Sound> open(const entropy::Deadline &deadline);
    // The one in use.
    entropy::Result<Device> usual(Kind kind);
    entropy::Result<> set_volume(const std::string &output, const std::vector<std::uint32_t> &volumes, bool sound_too);
    entropy::Result<> mute(Kind kind, const std::string &name, bool on);
};

}
