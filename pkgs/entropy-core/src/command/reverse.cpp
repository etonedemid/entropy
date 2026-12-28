// Author: etonedemid
// `entropy reverse list`. The rest is in src/reverse.
#include "commands.hpp"

namespace command {

int tell_points(Screen &screen, bool json) {
    const auto &found = every();
    const Limits lim = limits();
    const long held = used();
    if (json) {
        Json all = Json::array(), limit = Json::object(), out = Json::object();
        for (const Point &p : found) all.push(as_json(p));
        limit.set("home_gib", lim.home_gib);
        limit.set("system_count", lim.system_count);
        out.set("checkpoints", std::move(all));
        out.set("limits", std::move(limit));
        // round(x, 2): the nearest two digits, read again.
        const double gib = number<double>(with_digits(static_cast<double>(held) / (1U << 30U), 2)).value_or(0);
        std::string text = dumped(out);
        text.insert(text.size() - 1, ", \"used_gib\": " + shortest(gib));
        screen.line(text);
        return screen.show(0);
    }
    if (found.empty()) hand_over();
    std::vector<Cells> rows;
    long home = 0;
    for (const Point &p : found) {
        const bool marked = p.kind == "agent" || p.kind == "undo";
        rows.push_back({screen.dim(p.id), when(p.time), marked ? screen.pale(p.kind) : screen.dim(clean(p.kind)), must(cut(p.reason, 64)) + (p.pinned ? screen.pale("  [pinned]") : "")});
        home += p.scope == "home";
    }
    screen.head("checkpoints");
    screen.table(rows, Screen::pad);
    screen.line();
    screen.line(std::string(Screen::pad) + screen.meter(static_cast<double>(held) / static_cast<double>(lim.home_gib << 30)) + " " + screen.pale(size_of(static_cast<double>(held))) + " of " +
                std::to_string(lim.home_gib) + " GB, " + std::to_string(home) + " of your home; " + std::to_string(static_cast<long>(found.size()) - home) + " of the system");
    return screen.show(0);
}

}
