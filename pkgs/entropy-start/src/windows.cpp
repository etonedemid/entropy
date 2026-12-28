// Author: etonedemid
#include "windows.hpp"
#include "pattern.hpp"

using namespace entropy;

namespace start {

std::string sound(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const std::string_view before = text;
        if (next_letter(text)) {
            if (before.front() != '\0') out += before.substr(0, before.size() - text.size());
        } else out += "\uFFFD", text.remove_prefix(1);
    }
    return out;
}

std::optional<Json> json_of(std::string_view text) {
    if (auto all = Json::parse(text)) return all;
    return Json::parse(sound(text));
}

bool find_hyprland() {
    // One whose queue is full is stuck, not gone.
    auto lives = [](const std::string &folder) {
        if (folder.empty()) return false;
        const auto line = connect_unix(folder + "/.socket.sock", Deadline(std::chrono::milliseconds(200)));
        return line || !line.error().code;
    };
    if (lives(hyprland_folder())) return true;
    const std::string place = session_folder() + "/hypr/";
    std::string newest;
    timespec when{};
    for (const auto &entry : entries(place))
        if (auto is = status(place + entry.name); is && S_ISDIR(is->st_mode) && (newest.empty() || std::pair(is->st_mtim.tv_sec, is->st_mtim.tv_nsec) > std::pair(when.tv_sec, when.tv_nsec)) && lives(place + entry.name))
            newest = entry.name, when = is->st_mtim;
    if (newest.empty()) return false;
    ::setenv("HYPRLAND_INSTANCE_SIGNATURE", newest.c_str(), 1);
    return true;
}

std::optional<std::vector<Window>> windows_in(std::string_view text) {
    auto list = json_of(text);
    if (!list || list->type != Json::Array) return std::nullopt;
    std::vector<Window> out;
    for (const Json &one : list->items) {
        Window window;
        auto word = [&](const char *name) { const Json &value = one[name]; return value.is_string() ? sound(value.text) : std::string(); };
        window.address = word("address");
        // It goes into a line of Lua: a number and nothing else. A window that we cannot name is no reason to say that there is none.
        if (!window.address.starts_with("0x") || window.address.size() < 3 || window.address.size() > 18 || !std::ranges::all_of(window.address.substr(2), [](char c) { return hex_digit(c) >= 0; })) return std::nullopt;
        window.name = word("class"), window.title = word("title"), window.first_name = word("initialClass"), window.first_title = word("initialTitle");
        window.process = one["pid"].integer(), window.focused = one["focusHistoryID"].integer(), window.mapped = one["mapped"].type != Json::Bool || one["mapped"].flag;
        out.push_back(std::move(window));
    }
    return out;
}

Windows windows(std::chrono::milliseconds time) {
    if (hyprland_folder().empty()) return {};
    Deadline deadline(time);
    auto line = hyprland_send("j/clients", time);
    if (!line) return {line.error().code == ENOENT || line.error().code == ECONNREFUSED ? Windows::Answer::gone : Windows::Answer::silent, {}};
    auto said = listen_to(*line, deadline, 0, 8U << 20U);
    auto all = said ? windows_in(*said) : std::nullopt;
    if (!all) return {Windows::Answer::silent, {}};
    return {Windows::Answer::there, std::move(*all)};
}

bool dispatch(const std::string &call, std::string *said) {
    auto answer = hyprland_ask("/dispatch " + call, std::chrono::milliseconds(2000));
    if (said) *said = answer ? *answer : answer.error().text;
    return answer && trim(std::string_view(*answer)) == "ok";
}

}
