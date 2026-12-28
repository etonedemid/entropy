// Author: etonedemid
#include "points.hpp"

namespace command {
namespace {

std::map<std::string, std::string, std::less<>> settings(const std::string &path) {
    auto text = read_file(path);
    // Not a plain file, or too large: open() in Python has its own answer.
    if (!text && (text.error().code == 0 || text.error().code == EFBIG)) hand_over();
    return must(settings_of(text.value_or(std::string())));
}

const Json &held() {
    static const Json found = [] {
        const Json all = object_in(variable("ENTROPY_HELD").value_or("/var/lib/entropy/checkpoints/held.json"));
        const Json home = all["home"];
        if (home.truthy() && !home.is_object()) hand_over();
        return home.truthy() ? home : Json::object();
    }();
    return found;
}
// Nothing in held() about it: 0.
long bytes_of(const Point &p) {
    const Json *one = held().find(std::to_string(p.number));
    if (!one) return 0;
    const Json *bytes = one->is_object() ? one->find("bytes") : nullptr;
    if (!bytes || (bytes->type != Json::Null && (bytes->type != Json::Number || !bytes->is_int())) || std::fabs(bytes->num()) > 4e13) hand_over();      // 100,000 of them still add up
    return bytes->integer();
}

}

Limits limits() {
    const auto found = settings("/etc/entropy/checkpoints.conf");
    Limits out;
    for (auto [name, where] : {std::pair("HOME_GIB", &out.home_gib), std::pair("HOME_DAYS", &out.home_days), std::pair("HOME_COUNT", &out.home_count), std::pair("SYSTEM_COUNT", &out.system_count)}) {
        auto it = found.find(name);
        if (it == found.end()) continue;
        auto value = number<long>(it->second);
        if (!value || it->second.size() > 8) hand_over();       // int() takes more forms of a number
        *where = std::max(1L, *value);
    }
    return out;
}

std::optional<std::string> base(std::string_view scope) {
    static const std::string etc = variable("ENTROPY_SNAPPER_ETC").value_or("/etc/snapper/configs");
    static std::map<std::string, std::optional<std::string>, std::less<>> known;
    auto it = known.find(scope);
    if (it == known.end()) {
        const auto found = settings(etc + (scope == "home" ? "/home" : "/root"));
        auto name = found.find("SUBVOLUME");
        it = known.emplace(std::string(scope), name == found.end() ? std::nullopt : std::optional(name->second)).first;
    }
    return it->second;
}

std::vector<Point> read_points(bool temporary) {
    std::vector<Point> found;
    for (const std::string scope : {"home", "system"}) {
        const std::string of = base(scope).value_or("");
        if (of.empty()) continue;
        const std::string folder = of + (of.ends_with('/') ? "" : "/") + ".snapshots";
        auto open = open_folder(folder);
        if (!open && open.error().code == ENOENT) continue;
        auto names = open ? entries(*open) : std::unexpected(open.error());
        if (!names) hand_over();                            // most likely not ours to see, which has a hint
        for (const auto &[name, type] : *names) {
            try {
                if (!is_ascii(name)) hand_over();
                if (!std::ranges::all_of(name, is_digit)) continue;
                const std::string at = folder + "/" + name;
                auto xml = read_file(at + "/info.xml");
                if (!xml && (xml.error().code == 0 || xml.error().code == EFBIG)) hand_over();
                Point p = must(point_of(xml.value_or(std::string()), scope, name));
                if (!p.id.empty() && (temporary || p.kind != "temp") && is_folder(at + "/snapshot")) found.push_back(std::move(p));
            } catch (const ToPython &) {
                if (!completing) throw;          // one odd file, and the rest can still be offered
            }
        }
    }
    std::ranges::stable_sort(found, [](const Point &a, const Point &b) { return std::pair(a.time, a.number) > std::pair(b.time, b.number); });
    return found;
}
const std::vector<Point> &every() {
    static const std::vector<Point> all = read_points();
    return all;
}

long used(const std::vector<Point> &points) {
    long sum = 0;
    for (const Point &p : points) if (p.scope == "home") sum += bytes_of(p);
    return sum;
}
long used() { return used(every()); }

std::vector<Dropped> excess(const std::vector<Point> &points) { return excess(points, bytes_of); }

Json as_json(const Point &p) {
    Json out = Json::object();
    out.set("id", p.id);
    out.set("scope", p.scope);
    out.set("time", p.time);
    out.set("kind", p.kind);
    out.set("reason", p.reason);
    out.set("path", p.path ? Json(*p.path) : Json());
    out.set("pinned", p.pinned);
    return out;
}

}
