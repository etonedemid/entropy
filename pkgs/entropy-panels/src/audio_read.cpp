// Author: etonedemid
#include "audio_read.hpp"
#include <algorithm>
#include <entropy/json.hpp>
#include <entropy/text.hpp>

using namespace entropy;

namespace panels {

std::string availability(std::string_view listing, std::string_view header, std::string_view fronted) {
    std::string out, name;
    bool in_ports = false, available = false;
    std::size_t ports = 0;
    auto emit = [&] {
        if (name.empty()) return;
        const bool usable = !(!fronted.empty() && name == fronted) && (ports == 0 || available);
        out += name + (usable ? "\t1\n" : "\t0\n");
    };
    for (std::string_view line : lines(listing)) {
        const std::string_view text = trim_left(line);
        if (line.starts_with(header)) {
            emit();
            name.clear(), in_ports = available = false, ports = 0;
        } else if (text.starts_with("Name:")) {
            const auto parts = words(line);
            name = parts.size() > 1 ? std::string(parts[1]) : std::string();
        } else if (text == "Ports:") in_ports = true;
        else if (in_ports && line.starts_with("\tActive Port:")) in_ports = false;
        else if (in_ports && line.starts_with("\t\t")) {
            ++ports;
            if (!line.contains("not available")) available = true;
        }
    }
    emit();
    return out;
}

std::vector<std::string> program_streams(std::string_view listing) {
    std::vector<std::string> out;
    std::string_view id;
    for (std::string_view line : lines(listing)) {
        if (line.starts_with("Sink Input #")) {
            const auto parts = words(line);
            id = parts.size() > 2 ? parts[2].substr(1) : std::string_view();
        }
        constexpr std::string_view key = "application.name = ";
        const std::size_t at = line.find(key);
        if (at == line.npos) continue;
        std::string_view app = line.substr(line.rfind(key) + key.size());
        if (app.starts_with('"')) app.remove_prefix(1);
        if (app.ends_with('"')) app.remove_suffix(1);
        if (app != "EasyEffects" && !id.empty() && std::ranges::all_of(id, is_digit)) out.emplace_back(id);
    }
    return out;
}

std::vector<std::string> capture_streams(std::string_view listing) {
    std::vector<std::string> out;
    std::string_view id;
    bool filter = false;
    auto emit = [&] { if (!id.empty() && !filter && std::ranges::all_of(id, is_digit)) out.emplace_back(id); };
    for (std::string_view line : lines(listing)) {
        if (line.starts_with("Source Output #")) {
            emit();
            const auto parts = words(line);
            id = parts.size() > 2 ? parts[2].substr(1) : std::string_view();
            filter = false;
        }
        if (trim_left(line).starts_with("node.link-group = ")) filter = true;
    }
    emit();
    return out;
}

Sink next_sink(std::string_view json, std::string_view current, std::string_view fronted) {
    const auto all = Json::parse(json);
    if (!all || all->type != Json::Array) return {};
    std::vector<const Json *> usable;
    for (const Json &sink : all->items) {
        const Json &ports = sink["ports"];
        const bool there = ports.items.empty() || std::ranges::any_of(ports.items, [](const Json &p) { return !(p["availability"].is_string() && p["availability"].text == "not available"); });
        if (there && sink["name"].is_string() && (fronted.empty() || sink["name"].text != fronted)) usable.push_back(&sink);
    }
    if (usable.empty()) return {};
    std::size_t next = 0;
    for (std::size_t i = 0; i < usable.size(); ++i)
        if ((*usable[i])["name"].text == current) { next = (i + 1) % usable.size(); break; }
    const Json &it = *usable.at(next);
    Sink out;
    out.name = it["name"].text;
    const Json &properties = it["properties"];
    // wpctl counts in PipeWire's ids. The script gave it pactl's index, which is another number: that could make some other device the default.
    out.node = (properties["object.id"].type == Json::Null ? it["index"] : properties["object.id"]).str();
    for (const Json *say : {&it["description"], &properties["device.description"], &it["name"]})
        if (say->truthy()) { out.description = say->str(); break; }
    for (char &c : out.description)
        if (c == '\t' || c == '\r' || c == '\n' || c == '\0') c = ' ';
    const Json &volume = it["volume"];
    if (volume.is_object() && !volume.items.empty()) out.volume = volume.items.front()["value_percent"].is_string() ? volume.items.front()["value_percent"].text : "";
    if (out.volume.ends_with('%')) out.volume.pop_back();
    return out;
}

}
