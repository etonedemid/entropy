// Author: etonedemid
// The notices that keys and timers ask for.
#include "common.hpp"
#include <clocale>
#include <ctime>

namespace settings {
namespace {

// The time in the words of LOCALE, or in English where it was never made, as date does.
std::string date_in(const std::string &name, const char *format) {
    const std::time_t at = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&at, &local);
    const locale_t words = ::newlocale(LC_TIME_MASK | LC_CTYPE_MASK, name.c_str(), static_cast<locale_t>(nullptr));
    std::array<char, 512> out{};
    const std::size_t length = words ? ::strftime_l(out.data(), out.size(), format, &local, words) : std::strftime(out.data(), out.size(), format, &local);
    if (words) ::freelocale(words);
    return std::string(out.data(), length);
}

}

int notification_weather(Words) { return become({"entropy-shell", "shell", "toggle", "entropy.weather"}); }

int notification_time(Words) {
    // Day and month names follow the desktop's language right away; LC_TIME catches up at the next login.
    std::string locale = environment("LC_ALL");
    if (locale.empty()) locale = capture({"entropy-language", "locale"}, seconds(10)).text;
    // One moment feeds every part, so a notice sent at midnight cannot mix two days.
    const std::string whole = date_in(locale, "%A %H:%M\t%d %B %Y\t%V");
    const std::size_t one = whole.find('\t'), two = whole.find('\t', one + 1);
    if (one == std::string::npos || two == std::string::npos) return 1;
    const std::string said = translated({"time.now", whole.substr(0, one), whole.substr(one + 1, two - one - 1), whole.substr(two + 1)});
    return become({"entropy-notification-send", "-g", "\xef\x90\xba", "-u", "low", said});
}

int notification_battery(Words) {
    const std::string status_line = capture({"entropy-battery-status"}, seconds(20)).text;
    return become({"entropy-notification-send", "-g", "\xf3\xb0\x81\xb9", "-u", "low", status_line});
}

int battery_low(Words words) {
    if (words.size() != 1) return complain("Usage: entropy-battery-low <percentage>");
    const std::string &level = words[0];
    if (int code = notify({"-g", "\xf3\xb1\x90\x8b", "-u", "normal", translated({"battery.lowTitle"}), translated({"battery.lowBody", level}), "-i", "battery-caution", "-t", "30000"})) return code;
    return through({"entropy-hook", "battery-low", level});
}

}
