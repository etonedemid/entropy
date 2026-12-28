// Author: etonedemid
// What the parts of entropy-net share: how they end, and text the way the Python scripts had it.
#pragma once
#include <entropy/files.hpp>
#include <entropy/json.hpp>
#include <entropy/run.hpp>
#include <csignal>
#include <cstdio>
#include <cwctype>

namespace entropy::net {

using Words = std::vector<std::string>;

// What SIGPIPE was when we were started: a program that takes our place gets that, not our ignoring it.
inline void (*pipe_before)(int) = SIG_DFL;

// What became of the output: a full disk or a reader that is gone is no success.
inline Result<> &output() {
    static Result<> state;
    return state;
}
inline void out(std::string_view text) {
    if (output()) output() = write_all(1, text, "the output");
}
inline void err(std::string_view text) { (void)write_all(2, text, "the errors"); }
inline void line(std::string_view text) { out(std::string(text) + "\n"); }
inline int complain(std::string_view text, int code = 1) { err(std::string(text) + "\n"); return code; }

// A text from a file of /sys, without the line end. Nothing: the file cannot be read.
inline std::optional<std::string> small_file(const std::string &path) {
    auto text = read_file(path, 4096);
    if (!text) return std::nullopt;
    while (text->ends_with('\n')) text->pop_back();
    return *text;
}

// Small letters for names of devices and networks, which may be in any alphabet. Bad bytes stay as they are.
inline std::string lower_all(std::string_view text) {
    std::string small;
    for (std::size_t at = 0; at < text.size();) {
        std::size_t was = at;
        long point = utf8_next(text, at);
        if (point < 0) small += text.substr(was, at - was);
        else utf8_put(small, static_cast<long>(std::towlower(static_cast<std::wint_t>(point))));
    }
    return small;
}

// The first MOST characters of TEXT, filled to WIDTH with spaces. Characters are code points, as in Python.
inline std::string padded(std::string_view text, std::size_t width, std::size_t most = std::string::npos) {
    std::size_t at = 0, count = 0;
    for (; at < text.size() && count < most; ++count) utf8_next(text, at);
    std::string field(text.substr(0, at));
    if (count < width) field.append(width - count, ' ');
    return field;
}
inline std::size_t characters(std::string_view text) {
    std::size_t at = 0, count = 0;
    for (; at < text.size(); ++count) utf8_next(text, at);
    return count;
}

// A name from the air as text: what is no UTF-8 becomes '?', as nmcli shows it.
inline std::string readable(std::string_view bytes) {
    std::string clean;
    for (std::size_t at = 0; at < bytes.size();) {
        std::size_t was = at;
        long point = utf8_next(bytes, at);
        if (point < 0 || (point >= 0xd800 && point < 0xe000)) clean += '?';
        else clean += bytes.substr(was, at - was);
    }
    return clean;
}

// The same for a terminal or a line with fields: names come from strangers, and one with a line end or an escape sequence in it
// must not draw lines of its own.
inline std::string plain(std::string_view bytes) {
    std::string clean;
    for (std::size_t at = 0; at < bytes.size();) {
        std::size_t was = at;
        long point = utf8_next(bytes, at);
        if (point < 0x20 || (point >= 0x7f && point < 0xa0) || (point >= 0xd800 && point < 0xe000)) clean += '?';
        else clean += bytes.substr(was, at - was);
    }
    return clean;
}
inline void say(std::string_view text) { line(plain(text)); }

// "2.4", "5", "6" or "" for a frequency in MHz. The panel's Model.js has the same borders.
constexpr std::string_view band_of(std::uint32_t mhz) {
    if (mhz >= 2400 && mhz < 2500) return "2.4";
    if (mhz >= 4900 && mhz < 5925) return "5";
    if (mhz >= 5925 && mhz < 7125) return "6";
    return "";
}
// NetworkManager's words for the bands and ours.
constexpr std::string_view band_from_nm(std::string_view raw) { return raw == "bg" ? "2.4" : raw == "a" ? "5" : raw == "6GHz" ? "6" : "auto"; }
constexpr std::string_view band_to_nm(std::string_view band) { return band == "2.4" ? "bg" : band == "5" ? "a" : band == "6" ? "6GHz" : ""; }

// The commands.
int status(const Words &args);
int band(const Words &args);
int password(const Words &args);
int qr(const Words &args);
int signal_list(const Words &args);
int wifi(const Words &args);
int bluetooth(const Words &args);
int bluetooth_power(const Words &args);
int dns(const Words &args);
int captive_dns(const Words &args);
int captive_portal(const Words &args);
int speedtest(const Words &args);
int wifi_powersave(const Words &args);
int restart_wifi(const Words &args);
int restart_bluetooth(const Words &args);
int bluetooth_device(const Words &args);
int disk_speedtest(const Words &args);
int tailscale_send(const Words &args);
int tailscale_receive(const Words &args);

}
