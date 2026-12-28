// Author: etonedemid
// `entropy boot`: the list of systems. Choosing one is Python's (entropy/boot.py).
#include "commands.hpp"
#include "firmware.hpp"

namespace command {
namespace {

// Every variable in one read: the kernel makes a person who reads more than 100 times in a second wait.
std::optional<std::string> variable_in(const Fd &folder, const std::string &name) {
    auto file = open_file(name + "-8be4df61-93ca-11d2-aa0d-00e098032b8c", folder.get());
    if (!file) { if (file.error().code != ENOENT) hand_over(); return std::nullopt; }
    std::string out(1U << 16U, '\0');
    ssize_t n;
    do n = ::read(file->get(), out.data(), out.size()); while (n < 0 && errno == EINTR);
    if (n < 4 || static_cast<std::size_t>(n) == out.size()) hand_over();
    return out.substr(4, static_cast<std::size_t>(n) - 4);         // what comes first is about the variable itself
}
std::string id_of(std::uint32_t number) {
    std::string out;
    for (unsigned shift : {12U, 8U, 4U, 0U}) out += "0123456789ABCDEF"[number >> shift & 15U];
    return out;
}
std::string one_id(const Fd &folder, const std::string &name) {
    auto value = variable_in(folder, name);
    if (!value) return {};
    if (value->size() != 2) hand_over();
    return id_of(little(*value));
}

struct List {
    std::vector<Start> found;
    std::string now, next;
    std::vector<std::string> order;
};
List entries_of_firmware() {
    if (stand_in("efibootmgr")) hand_over();
    auto folder = open_folder("/sys/firmware/efi/efivars");
    auto names = folder ? entries(*folder) : std::unexpected(folder.error());
    if (!names) hand_over();
    List out;
    out.now = one_id(*folder, "BootCurrent");
    out.next = one_id(*folder, "BootNext");
    auto order = variable_in(*folder, "BootOrder");
    if (!order || order->size() % 2) hand_over();
    for (std::string_view rest = *order; !rest.empty(); rest.remove_prefix(2)) out.order.push_back(id_of(little(rest.substr(0, 2))));
    std::vector<std::string> ids;
    for (const auto &[name, type] : *names) {
        if (name.size() != 45 || !name.starts_with("Boot") || !name.ends_with("-8be4df61-93ca-11d2-aa0d-00e098032b8c")) continue;
        const std::string id = name.substr(4, 4);
        if (!std::ranges::all_of(id, [](char c) { return hex_digit(c) >= 0; })) continue;
        if (std::ranges::any_of(id, is_lower)) hand_over();
        ids.push_back(id);
    }
    std::ranges::sort(ids);
    for (const auto &id : ids) {
        auto value = variable_in(*folder, "Boot" + id);
        out.found.push_back(must(value ? entry_of(*value, id) : std::nullopt));
    }
    auto place = [&](const Start &e) { return std::ranges::find(out.order, e.id) - out.order.begin(); };
    std::ranges::stable_sort(out.found, {}, place);
    return out;
}

// Where TEXT has WORD standing alone.
bool has_word(std::string_view text, std::string_view word) {
    for (std::size_t at = 0; (at = text.find(word, at)) != text.npos; ++at)
        if ((!at || !is_word(text[at - 1])) && (at + word.size() == text.size() || !is_word(text[at + word.size()]))) return true;
    return false;
}
bool fits(std::string_view name, const Start &e) {
    const std::string label = lower(e.label);
    if (name == "entropy") return e.path.ends_with("\\entropyos\\entropyos.efi");
    if (name == "lts") return e.path.ends_with("\\entropyos-lts.efi");
    if (name == "rewind") return e.path.ends_with("\\entropyos-rewind.efi");
    if (name == "windows") return e.path.ends_with("\\bootmgfw.efi") || label.contains("windows");
    if (name == "fortnite") return has_word(label, "eac") || label.contains("fortnite") || label.contains("anticheat") || label.contains("anti-cheat") || e.path.contains("cachyos-eac");
    return name == "cachyos" && (label.contains("cachyos") || label.starts_with("limine") || e.path.starts_with("\\efi\\limine\\"));
}

}

int tell_boot(Screen &screen, bool json) {
    std::optional<Asked> asked;
    if (!variable("PATH")) hand_over();       // Python looks in the usual folders then
    if (!program(tool("bootctl")).empty()) asked.emplace(std::vector{tool("bootctl"), std::string("reboot-to-firmware")});
    const List list = entries_of_firmware();
    std::map<std::string, const Row *> names;
    for (const Row &title : boot_names) {
        auto it = std::ranges::find_if(list.found, [&](const Start &e) { return !names.contains(e.id) && fits(title.name, e); });
        if (it != list.found.end()) names.emplace(it->id, &title);
    }
    const bool firmware = asked && trim(std::string_view(asked->hear().text)) == "active";
    Json all = Json::array();
    std::vector<Cells> rows;
    for (const Start &e : list.found) {
        auto it = names.find(e.id);
        const Row *name = it == names.end() ? nullptr : it->second;
        const bool running = e.id == list.now, next = e.id == list.next && !firmware, first = !list.order.empty() && e.id == list.order.front();
        Json one = Json::object();
        one.set("id", e.id);
        one.set("label", e.label);
        one.set("path", e.path);
        one.set("active", e.active);
        one.set("name", name ? Json(std::string(name->name)) : Json());
        one.set("running", running);
        one.set("next", next);
        one.set("default", first);
        all.push(std::move(one));
        std::vector<std::string> marks;
        for (auto [word, on] : {std::pair("running", running), std::pair("starts next", next), std::pair("default", first), std::pair("off", !e.active)}) if (on) marks.emplace_back(word);
        const std::string said = joined(marks, ", ");
        rows.push_back({name ? screen.pale(name->name) : screen.dim(e.id), must(cut(name ? name->text : e.label, 44)), next ? screen.pale(said) : screen.dim(said)});
    }
    if (json) {
        Json out = Json::object();
        out.set("entries", std::move(all));
        out.set("firmware_next", firmware);
        screen.line(dumped(out));
        return screen.show(0);
    }
    rows.push_back({screen.pale("firmware"), std::string(boot_names.back().text), firmware ? screen.pale("starts next") : ""});
    screen.head("start once into");
    screen.table(rows, Screen::pad);
    screen.keys({{"entropy boot NAME", "starts it once"}, {"entropy boot NAME --now", "restarts into it"}});
    return screen.show(0);
}

}
