// Author: etonedemid
// The round that the input key goes: Fcitx's methods, and in the place of its plain keyboard the layouts of Hyprland.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <algorithm>

namespace entropy::session {

struct Methods {
    std::vector<std::string> methods;
    std::string current, name, label, language;
    [[nodiscard]] bool has(const std::string &method) const { return std::ranges::find(methods, method) != methods.end(); }
    [[nodiscard]] std::string line() const {
        Json list = Json::array(), out = Json::object();
        for (const std::string &m : methods) list.push(m);
        out.set("methods", std::move(list)); out.set("current", current); out.set("name", name); out.set("label", label); out.set("language", language);
        return out.dump(false, false);
    }
};

struct Board {
    std::string name, layout;       // "us,de"
    long active = 0;
    [[nodiscard]] long layouts() const { return std::ranges::count(layout, ',') + 1; }
    // Buttons and what programs make up are keyboards too, for Hyprland.
    [[nodiscard]] bool typed_on() const {
        constexpr std::array<std::string_view, 5> others{"hl-virtual-keyboard", "power-button", "sleep-button", "lid-switch", "video-bus"};
        return std::ranges::none_of(others, [&](std::string_view o) { return name.starts_with(o); });
    }
};
inline std::optional<std::vector<Board>> read_boards(std::string_view answer) {
    auto all = Json::parse(answer);
    if (!all || !all->is_object()) return std::nullopt;
    std::vector<Board> out;
    for (const Json &k : (*all)["keyboards"].items) out.push_back({k["name"].text, k["layout"].text, std::clamp(k["active_layout_index"].integer(), 0L, 63L)});
    return out;
}

// The one that speaks for the desktop: of the layout lists that offer a choice the most common one, and of its keyboards the one furthest along.
inline const Board *speaker(const std::vector<Board> &all) {
    const Board *best = nullptr;
    auto common = [&](const Board &b) { return std::ranges::count(all, b.layout, &Board::layout); };
    for (const Board &b : all) {
        if (!b.typed_on() || b.layouts() < 2) continue;
        if (!best || common(b) > common(*best) || (b.layout == best->layout && b.active > best->active)) best = &b;
    }
    return best;
}
struct Turn {
    std::string board;
    long index = 0;
};
// All keyboards with that list, to one place in it: INDEX, or STEP further.
inline std::vector<Turn> turns(const std::vector<Board> &all, std::optional<long> index, long step) {
    std::vector<Turn> out;
    const Board *one = speaker(all);
    if (!one) return out;
    long to = index.value_or((one->active + step + one->layouts()) % one->layouts());
    for (const Board &b : all) if (b.layout == one->layout && !b.name.empty()) out.push_back({b.name, to});
    return out;
}

struct Choice {
    std::string method;
    std::optional<long> layout;
    bool operator==(const Choice &) const = default;
};
inline std::optional<Choice> next_choice(const Methods &state, const std::vector<Board> &all, long step) {
    auto after = [&](const auto &list, auto found) {
        auto n = static_cast<long>(list.size());
        return list.at(static_cast<std::size_t>(((found - list.begin()) + step + n) % n));
    };
    const Board *one = speaker(all);
    auto plain = std::ranges::find_if(state.methods, [](const std::string &m) { return m.starts_with("keyboard-"); });
    if (!one || plain == state.methods.end()) {
        auto here = std::ranges::find(state.methods, state.current);
        if (state.methods.size() < 2 || here == state.methods.end()) return std::nullopt;
        return Choice{after(state.methods, here), std::nullopt};
    }
    std::vector<Choice> round;
    for (const std::string &m : state.methods)
        if (m != *plain) round.push_back({m, std::nullopt});
        else for (long i = 0; i < one->layouts(); ++i) round.push_back({m, i});
    std::string current = state.current.empty() ? *plain : state.current;
    auto here = std::ranges::find(round, Choice{current, current == *plain ? std::optional(one->active) : std::nullopt});
    if (here == round.end()) return std::nullopt;
    return after(round, here);
}

// Where Fcitx keeps its settings, by the rules of Fcitx: HOME, FCITX_CONFIG_HOME and XDG_CONFIG_HOME of its own process, whose folder is CWD.
inline std::string profile_path(const std::string &own_home, const std::string &fcitx_home, const std::string &config_home, const std::string &cwd) {
    auto from = [](const std::string &base, const std::string &path) { return path.starts_with('/') ? path : base + "/" + path; };
    std::string raw = (fcitx_home.empty() ? from(own_home, config_home.empty() ? ".config" : config_home) + "/fcitx5" : from(cwd, fcitx_home)) + "/profile";
    // Cleaned as text, before any link is followed.
    std::vector<std::string_view> parts;
    for (std::string_view rest = raw; !rest.empty();) {
        std::string_view part = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        if (part == "..") { if (!parts.empty()) parts.pop_back(); }
        else if (!part.empty() && part != ".") parts.push_back(part);
    }
    std::string out;
    for (std::string_view part : parts) (out += '/') += part;
    return out;
}

}
