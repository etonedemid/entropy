// Author: etonedemid
// When not to look for updates unasked: while a game runs, without a network, or where each byte is paid for.
#pragma once
#include "places.hpp"

namespace updater {

inline constexpr long often = 6 * 3600;

// Has it been long enough? A clock that was set back makes the last look one of the future.
inline bool due(const Shown &s, long at) {
    const auto past = [&](long then) { return then <= 0 || at - then >= often - 300 || then - at > 300; };
    if (s.busy() || s.state == "looking") return false;
    if (s.state == "done" && s.after && !(s.after->restart.empty() && s.after->login.empty())) return false;     // that is what is needed next
    if (s.state == "failed" && s.error && (s.error->step == "install" || s.error->step == "images")) return false;    // nor may this be forgotten
    return past(s.checked) && past(s.ended);
}

// The first minutes of a login are for whoever logged in. The lock is made at its beginning and never written again.
inline bool just_begun(const Places &at) {
    const auto made = status(at.serving);
    return made && now() >= made->st_mtim.tv_sec && now() - made->st_mtim.tv_sec < 170;
}

// The warden knows the games. What it wrote counts while it lives.
inline bool game_runs(const Places &at) {
    for (const Entry &e : entries(std::string("/proc")))
        if (number<long>(e.name)) if (const std::string name = text_of("/proc/" + e.name + "/comm", 64); first_line(name) == "cold_start") return true;
    const std::string pid = text_of(at.session + "/entropy/entropyd.pid", 64);
    const auto warden = number<long>(trim(std::string_view(pid)));
    if (!warden) return false;
    if (const std::string name = text_of("/proc/" + std::to_string(*warden) + "/comm", 64); first_line(name) != "entropyd") return false;
    const auto said = Json::parse(text_of(at.session + "/entropy/gpu.json", 1U << 20U));
    return said && flag_in((*said)["game"], "running");
}

// NetworkManager's word: "u 4" for each, its Metered (1 yes, 3 probably) and Connectivity (1 none, 2 a login page, 3 not to the
// internet). Without it, pacman finds out.
inline bool network_is_free(std::string_view answer) {
    const auto said = lines(answer);
    const auto value = [&](std::size_t line) { return line < said.size() && said.at(line).starts_with("u ") ? number<int>(said.at(line).substr(2)).value_or(0) : 0; };
    const int metered = value(0), reach = value(1);
    return metered != 1 && metered != 3 && (reach < 1 || reach > 3);
}
inline bool network_is_free() {
    auto answer = run({.words = {tool("busctl"), "--system", "--timeout=2", "get-property", "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager",
                                 "Metered", "Connectivity"}, .time = seconds(4), .answer = true, .limit = 4096});
    return !answer || answer->code || network_is_free(answer->text);
}

}
