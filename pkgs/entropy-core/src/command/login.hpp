// Author: etonedemid
// greetd's settings as `entropy login` reads them: the two patterns of current() in entropy/login.py.
#pragma once
#include "letters.hpp"

namespace command {

struct Login {
    bool known = false, alone = false;      // alone: it signs in by itself
    std::string user;
};

// Where a line starts with START, from the end back or from the front on.
inline std::vector<std::size_t> line_starts(std::string_view text, std::string_view start) {
    std::vector<std::size_t> out;
    for (std::size_t at = 0; (at = text.find(start, at)) != text.npos; ++at)
        if (!at || text[at - 1] == '\n') out.push_back(at);
    return out;
}

inline std::optional<Login> login_of(std::string_view text) {
    if (!is_plain(text)) return std::nullopt;
    Login out;
    // ^command = "\S*/greeter ?([^"]*)"
    constexpr std::string_view command = "command = \"", greeter = "/greeter";
    for (std::size_t at : line_starts(text, command)) {
        std::string_view rest = text.substr(at + command.size());
        const std::string_view word = rest.substr(0, rest.find_first_of(" \t\n"));
        for (std::size_t end = word.rfind(greeter); end != word.npos && !out.known; end = end ? word.rfind(greeter, end - 1) : word.npos) {
            std::string_view user = rest.substr(end + greeter.size());
            if (!user.contains('"')) continue;
            if (user.starts_with(' ')) user.remove_prefix(1);
            out.user = user.substr(0, user.find('"'));
            out.known = true;
        }
        if (out.known) break;
    }
    if (!out.known) return out;
    // ^\[initial_session\][^\[]*^user = "([^"]+)"
    constexpr std::string_view section = "[initial_session]", user = "user = \"";
    for (std::size_t at : line_starts(text, section)) {
        const std::size_t from = at + section.size(), end = std::min(text.find('[', from), text.size());
        const auto places = line_starts(text, user);
        for (auto it = places.rbegin(); it != places.rend(); ++it) {
            if (*it < from || *it > end) continue;
            const std::string_view name = text.substr(*it + user.size());
            const std::size_t quote = name.find('"');
            if (!quote || quote == name.npos) continue;
            out.alone = true;
            out.user = name.substr(0, quote);
            return out;
        }
    }
    return out;
}

}
