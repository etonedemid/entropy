// Author: etonedemid
// Which key is which: the few we want, read from the keymap that the compositor sends as text. A layout may have Escape on Caps Lock.
#pragma once
#include <entropy/text.hpp>
#include <map>

namespace capture {

enum class Key : std::uint8_t { none, escape, enter, tab, back_tab, left, right, up, down, space };

class Keymap {
    std::map<std::uint32_t, Key> known;         // by the kernel's number of the key

    // By its name or its number, as xkbcommon writes them.
    static Key called(std::string_view name) {
        struct Name { std::string_view name; std::uint32_t number; Key key; };
        static constexpr auto names = std::to_array<Name>({{"Escape", 0xff1b, Key::escape}, {"Return", 0xff0d, Key::enter}, {"KP_Enter", 0xff8d, Key::enter}, {"Tab", 0xff09, Key::tab}, {"ISO_Left_Tab", 0xfe20, Key::back_tab},
            {"Left", 0xff51, Key::left}, {"Up", 0xff52, Key::up}, {"Right", 0xff53, Key::right}, {"Down", 0xff54, Key::down}, {"KP_Left", 0xff96, Key::left}, {"KP_Up", 0xff97, Key::up}, {"KP_Right", 0xff98, Key::right},
            {"KP_Down", 0xff99, Key::down}, {"space", 0x20, Key::space}});
        const auto number = name.starts_with("0x") ? entropy::number<std::uint32_t>(name.substr(2), 16) : std::nullopt;
        auto at = std::ranges::find_if(names, [&](const Name &n) { return n.name == name || (number && n.number == *number); });
        return at == names.end() ? Key::none : at->key;
    }
    // Up to the next C, which is taken too. Nothing left when there is none.
    static std::string_view until(std::string_view &rest, char c) {
        const std::size_t at = rest.find(c);
        const auto out = rest.substr(0, at);
        rest.remove_prefix(at == std::string_view::npos ? rest.size() : at + 1);
        return at == std::string_view::npos ? std::string_view() : out;
    }
    // "<ESC>", the next one.
    static std::string_view name(std::string_view &rest) { (void)until(rest, '<'); return until(rest, '>'); }
public:
    // The keys of a usual keyboard: for a keymap that says nothing we understand.
    Keymap() : known{{1, Key::escape}, {28, Key::enter}, {96, Key::enter}, {15, Key::tab}, {105, Key::left}, {106, Key::right}, {103, Key::up}, {108, Key::down}, {57, Key::space}} {}

    // Two parts: "<ESC> = 9;" gives the names numbers, and "key <ESC> { [ Escape ] };" says what stands on it, the plain one first.
    explicit Keymap(std::string_view text) : Keymap() {
        const std::size_t middle = text.find("xkb_symbols");
        if (middle == std::string_view::npos) return;
        std::map<std::string_view, std::uint32_t> numbers;
        const std::string_view codes_end = "xkb_types";
        for (auto rest = text.substr(0, std::min(middle, text.find(codes_end))); !rest.empty();) {
            const auto key = name(rest);
            auto value = until(rest, ';');
            const std::size_t equals = value.find('=');
            if (key.empty() || equals == std::string_view::npos) continue;
            // X counts from eight.
            if (auto code = entropy::number<std::uint32_t>(entropy::trim(value.substr(equals + 1))); code && *code >= 8 && *code < 1024) numbers.emplace(key, *code - 8);
        }
        std::map<std::uint32_t, Key> found;
        for (auto rest = text.substr(middle); !rest.empty();) {
            const auto key = name(rest);
            auto what = until(rest, ';');
            const std::size_t group = what.find("symbols[");
            if (group != std::string_view::npos) what.remove_prefix(std::min(what.size(), group + 8));
            (void)until(what, '[');
            const auto first = entropy::trim(what.substr(0, what.find_first_of(",]")));
            auto number = numbers.find(key);
            if (number == numbers.end()) continue;
            if (const Key is = called(first); is != Key::none) found[number->second] = is;
        }
        if (found.empty()) return;
        // There is always a way out, whatever else stands on that key.
        if (std::ranges::none_of(found, [](const auto &one) { return one.second == Key::escape; })) found[1] = Key::escape;
        known = std::move(found);
    }
    [[nodiscard]] Key at(std::uint32_t code) const { auto found = known.find(code); return found == known.end() ? Key::none : found->second; }
};

}
