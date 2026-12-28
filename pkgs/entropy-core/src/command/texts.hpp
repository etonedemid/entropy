// Author: etonedemid
// Every word the command knows and what its help says, cut out of the Python modules while this is compiled: one text, one place.
// Each file that includes this has all of it for itself (constexpr and static, never inline): g++ with the sanitizers does not look
// into inline objects while it compiles.
#pragma once
#include "letters.hpp"

namespace command {

struct Row {
    std::string_view name, text;
};

namespace embedded {
// The start of each module, where its texts are.
using File = std::array<unsigned char, 4000>;
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"     // g++ has #embed in C++ without a word about it
#endif
constexpr File main_ = {
#embed "../../files/usr/lib/entropy/entropy/__init__.py" limit(4000)
};
constexpr File status_ = {
#embed "../../files/usr/lib/entropy/entropy/status.py" limit(4000)
};
constexpr File reverse_ = {
#embed "../../files/usr/lib/entropy/entropy/reverse.py" limit(4000)
};
constexpr File update_ = {
#embed "../../files/usr/lib/entropy/entropy/update.py" limit(4000)
};
constexpr File doctor_ = {
#embed "../../files/usr/lib/entropy/entropy/doctor.py" limit(4000)
};
constexpr File gpu_ = {
#embed "../../files/usr/lib/entropy/entropy/gpu.py" limit(4000)
};
constexpr File boot_ = {
#embed "../../files/usr/lib/entropy/entropy/boot.py" limit(4000)
};
constexpr File login_ = {
#embed "../../files/usr/lib/entropy/entropy/login.py" limit(4000)
};
constexpr File bang_ = {
#embed "../../files/usr/lib/entropy/entropy/bang.py" limit(4000)
};
constexpr File kit_ = {
#embed "../../files/usr/lib/entropy/entropy/kit.py" limit(4000)
};
constexpr File adopt_ = {
#embed "../../files/usr/lib/entropy/entropy/adopt.py" limit(4000)
};
#ifdef __clang__
#pragma clang diagnostic pop
#endif

// The place behind WHAT. Not there: this does not compile.
consteval std::size_t behind(const File &file, std::string_view what, std::size_t from) {
    for (std::size_t at = from; at + what.size() <= file.size(); ++at) {
        std::size_t same = 0;
        while (same < what.size() && static_cast<char>(file.at(at + same)) == what.at(same)) ++same;
        if (same == what.size()) return at + same;
    }
    throw "the text is not in the module";
}
struct Part { std::size_t from, size; };
consteval Part between(const File &file, std::string_view start, std::string_view end) {
    const std::size_t from = behind(file, start, 0);
    return {from, behind(file, end, from) - end.size() - from};
}
// No escapes and nothing but ASCII in it, so that what stands in the file is what Python has.
template <std::size_t SIZE> consteval std::array<char, SIZE> letters_of(const File &file, std::size_t from) {
    std::array<char, SIZE> out{};
    for (std::size_t i = 0; i < SIZE; ++i) {
        const unsigned char c = file.at(from + i);
        if (c == '\\' || c >= 0x80 || (c < 0x20 && c != '\n')) throw "a letter that would need care";
        out.at(i) = static_cast<char>(c);
    }
    return out;
}
template <const auto &FILE> constexpr Part usage_part = between(FILE, "\nUSAGE = \"\"\"", "\"\"\"");
template <const auto &FILE> constexpr auto usage_letters = letters_of<usage_part<FILE>.size>(FILE, usage_part<FILE>.from);
template <const auto &FILE> constexpr std::string_view usage{usage_letters<FILE>.data(), usage_letters<FILE>.size()};

constexpr Part commands_part = between(main_, "\nCOMMANDS = {\n", "}"), desktop_part = between(main_, "\nDESKTOP = {\n", "}");
constexpr auto commands_letters = letters_of<commands_part.size>(main_, commands_part.from);
constexpr auto desktop_letters = letters_of<desktop_part.size>(main_, desktop_part.from);

// Lines of "name": "text",
consteval std::size_t count_rows(std::string_view lines) {
    std::size_t n = 0;
    for (char c : lines) n += c == '\n';
    return n;
}
template <std::size_t N> consteval std::array<Row, N> rows(std::string_view text) {
    std::array<Row, N> out;
    auto quoted = [&] {
        text.remove_prefix(text.find('"') + 1);
        auto found = text.substr(0, text.find('"'));
        text.remove_prefix(found.size() + 1);
        return found;
    };
    for (Row &row : out) {
        const auto line = text.substr(0, text.find('\n'));
        std::size_t quotes = 0;
        for (char c : line) quotes += c == '"';
        if (quotes != 4) throw "one name and one text in a line";
        row.name = quoted();
        row.text = quoted();
        text.remove_prefix(text.find('\n') + 1);
    }
    return out;
}
constexpr std::string_view commands_text{commands_letters.data(), commands_letters.size()}, desktop_text{desktop_letters.data(), desktop_letters.size()};
}

constexpr auto commands = embedded::rows<embedded::count_rows(embedded::commands_text)>(embedded::commands_text);
constexpr auto desktop_words = embedded::rows<embedded::count_rows(embedded::desktop_text)>(embedded::desktop_text);

static constexpr bool is_command(std::string_view word) {
    for (const Row &row : commands) if (row.name == word) return true;
    return false;
}

namespace embedded {
constexpr std::array usages{Row{"status", usage<status_>}, Row{"reverse", usage<reverse_>}, Row{"update", usage<update_>}, Row{"doctor", usage<doctor_>},
                            Row{"gpu", usage<gpu_>}, Row{"boot", usage<boot_>}, Row{"login", usage<login_>}, Row{"bang", usage<bang_>},
                            Row{"kit", usage<kit_>}, Row{"adopt", usage<adopt_>}};
}
// What `entropy WORD --help` prints; "" for help itself, which has none.
static constexpr std::string_view usage_of(std::string_view word) {
    for (const Row &row : embedded::usages) if (row.name == word) return row.text;
    return {};
}
static_assert([] {
    for (const Row &row : commands) if (row.name != "help" && usage_of(row.name).empty()) return false;
    return true;
}(), "a command of __init__.py has no usage here");

}
