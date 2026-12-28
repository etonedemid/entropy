// Author: etonedemid
// Programs that are asked something, side by side. A test puts another in the place of NAME with ENTROPY_CMD_NAME=/path.
#pragma once
#include <entropy/json.hpp>
#include "screen.hpp"

namespace command {

inline std::optional<std::string> stand_in(std::string_view name) {
    std::string key = "ENTROPY_CMD_";
    for (char c : name) key += c == '-' ? '_' : to_upper(c);
    auto found = variable(key.c_str());
    if (found && found->empty()) hand_over();
    return found;
}
inline std::string tool(std::string_view name) { return stand_in(name).value_or(std::string(name)); }

// Started at once, heard later.
class Asked {
    std::string name;
    std::optional<Child> child;
    Deadline deadline;
public:
    // WORDS names the program itself. Not there at all is an empty answer with 127, as in sysu.run.
    explicit Asked(std::vector<std::string> words, std::chrono::milliseconds time = std::chrono::seconds(10), std::vector<std::string> around = {"LC_ALL=C.UTF-8"})
        : name(words.front()), deadline(time) {
        // In our own group, so that Ctrl-C and a closed window end it with us. It reads an empty line, not what we read.
        auto started = start({.words = std::move(words), .time = time, .input = "\n", .environment = std::move(around), .terminal = true, .answer = true});
        if (started) child.emplace(std::move(*started));
        else if (started.error().code != ENOENT) hand_over();
    }
    // Too slow, or more than anyone would print: Python looks at it itself.
    Answer hear() { return heard().or_else([]() -> std::optional<Answer> { hand_over(); }).value(); }
    // Nothing when it was too slow, for a question whose time is over in Python as well.
    std::optional<Answer> heard() {
        Answer out{127, {}};
        if (!child) return out;
        std::array<char, 1U << 14U> buffer;
        for (;;) {
            pollfd ends{child->out.get(), POLLIN, 0};
            const int n = ::poll(&ends, 1, deadline.left());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return std::nullopt;
            const ssize_t got = ::read(child->out.get(), buffer.data(), buffer.size());
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;
            out.text.append(buffer.data(), static_cast<std::size_t>(got));
            if (out.text.size() > (4U << 20U)) hand_over();
        }
        auto code = child->wait(deadline);
        if (!code) return std::nullopt;
        out.code = *code;
        return out;
    }
};

// -- JSON as Python has it in its hands
inline std::optional<Json> json_of(const std::string &text) { return Json::parse(text); }
// The object in a file; an empty one when there is none, as read_json(PATH, {}).
inline Json object_in(const std::string &path) {
    auto text = read_file(path, 1U << 18U);
    if (text && !is_text(*text)) hand_over();
    if (!text) { if (text.error().code == 0 || text.error().code == EFBIG) hand_over(); return Json::object(); }
    auto found = Json::parse(*text);
    return found && found->is_object() ? *std::move(found) : Json::object();
}
// json.dumps writes a number with a point its own way, and -0 as 0.
inline bool has_odd_number(const Json &value) {
    if (value.type == Json::Number) return !value.is_int() || value.text == "-0";
    return std::ranges::any_of(value.items, has_odd_number);
}
inline std::string dumped(const Json &value) {
    if (has_odd_number(value)) hand_over();
    return value.dump(true, false);
}
// str() of a text, a whole number or None.
inline std::string said(const Json &value) {
    if (value.type == Json::Null) return "None";
    if ((value.type != Json::String && value.type != Json::Number) || has_odd_number(value) || !is_text(value.text)) hand_over();
    return value.text;
}
inline double amount(const Json &value) {
    if (value.type != Json::Number) hand_over();
    return value.num();
}

}
