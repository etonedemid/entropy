// Author: etonedemid
// What lies on the desktop, and which programs open it.
#include "desk.hpp"
#include "entry.hpp"
#include <algorithm>
#include <array>
#include <set>

using namespace entropy;

namespace desk {

namespace {

constexpr const char *wanted = "standard::content-type,standard::icon,standard::size,thumbnail::path,thumbnail::is-valid";
constexpr std::array<std::string_view, 7> pictures{"image/png", "image/jpeg", "image/webp", "image/gif", "image/bmp", "image/svg+xml", "image/avif"};
constexpr goffset largest_picture = 40 << 20;

Json text_list(const std::vector<std::string> &from) {
    Json out = Json::array();
    for (const auto &one : from) out.push(shown(one));
    return out;
}

std::vector<std::string> icon_names(GIcon *icon) {
    if (!icon || !G_IS_THEMED_ICON(icon)) return {};
    auto names = texts(g_themed_icon_get_names(G_THEMED_ICON(icon)));
    std::erase_if(names, [](const std::string &name) { return name.ends_with("-symbolic"); });
    return names;
}

// A folder can have an icon of its own, as KDE writes it down.
std::string own_icon(const std::string &folder) {
    const auto text = read_file(folder + "/.directory", 1U << 20U);
    if (!text) return {};
    const auto keys = own(g_key_file_new());
    if (!g_key_file_load_from_data(keys.get(), text->data(), text->size(), G_KEY_FILE_NONE, nullptr)) return {};
    return said(own(g_key_file_get_string(keys.get(), "Desktop Entry", "Icon", nullptr)));
}

bool installed(const std::string &program) { return own(g_find_program_in_path(program.c_str())) != nullptr; }

// Nothing where it has gone meanwhile. The order of the keys is that of files.py.
std::optional<Json> describe(const std::string &where, const std::string &name, bool &growing) {
    const std::string path = where + "/" + name, label = shown(name);
    Json item;
    item.set("name", key(name));
    item.set("written", "");
    item.set("path", spoken(path));
    item.set("label", label);
    item.set("kind", "file");
    item.set("icons", Json::array());
    item.set("picture", "");
    item.set("off", false);
    const auto launcher = Launcher::of(path);
    if (launcher) {
        const auto may = trusted(path);
        if (!may) return std::nullopt;
        if (*may) {
            const std::string program = launcher->word("TryExec"), plain = label.substr(0, label.size() - 8);
            const std::string called = launcher->local_word("Name");
            item.set("kind", "launcher");
            item.set("label", called.empty() ? plain : called);
            item.set("off", !program.empty() && !installed(program));
            item.set("icon", launcher->local_word("Icon"));
            item.set("id", plain);
            item.set("startupClass", launcher->word("StartupWMClass"));
            return item;
        }
        item.set("kind", "untrusted");
    }
    const auto is = status(path);
    if (!is) {      // a link to nowhere
        if (!is_link(path)) return std::nullopt;
        item.set("icons", text_list({"inode-symlink", "text-x-generic"}));
        item.set("off", true);
        return item;
    }
    if (is_tree(*is)) {
        item.set("kind", "folder");
        std::vector<std::string> icons{own_icon(path), "folder"};
        if (icons.front().empty()) icons.erase(icons.begin());
        item.set("icons", text_list(icons));
        return item;
    }
    const auto info = own(g_file_query_info(here(path).get(), wanted, G_FILE_QUERY_INFO_NONE, nullptr, nullptr));
    if (!info) return std::nullopt;
    std::string kind = said(g_file_info_get_content_type(info.get()));
    std::vector<std::string> icons = icon_names(g_file_info_get_icon(info.get()));
    const goffset size = g_file_info_get_size(info.get());
    if (size == 0 && S_ISREG(is->st_mode)) {      // empty says nothing, its name does
        kind = said(own(g_content_type_guess(name.c_str(), nullptr, 0, nullptr)));
        icons = icon_names(own(g_content_type_get_icon(kind.c_str())).get());
    }
    item.set("icons", text_list(icons));
    std::string picture;
    if (g_file_info_get_attribute_boolean(info.get(), G_FILE_ATTRIBUTE_THUMBNAIL_IS_VALID)) picture = said(g_file_info_get_attribute_byte_string(info.get(), G_FILE_ATTRIBUTE_THUMBNAIL_PATH));
    if (picture.empty() && std::ranges::contains(pictures, kind) && size < largest_picture && json_read::valid_utf8(path)) picture = path;
    if (picture.empty()) return item;
    item.set("picture", shown(picture));
    item.set("written", std::to_string(static_cast<long long>(is->st_mtim.tv_sec) * 1'000'000'000 + is->st_mtim.tv_nsec));
    timespec now{};
    ::clock_gettime(CLOCK_REALTIME, &now);
    growing = growing || std::pair(now.tv_sec - 4, now.tv_nsec) < std::pair(is->st_mtim.tv_sec, is->st_mtim.tv_nsec);
    return item;
}

}

int list(Words) {
    const std::string where = desktop();
    struct Item {
        bool file;
        std::string order;
        Json what;
    };
    std::vector<Item> items;
    std::string mark;
    bool growing = false, halves = false;
    const auto is = where.empty() ? std::nullopt : status(where);
    if (is && is_tree(*is)) {
        mark = std::to_string(is->st_dev) + ":" + std::to_string(is->st_ino);
        for (const Entry &one : entries(where, 5'000'000)) {
            halves = halves || one.name.starts_with(".entropy-");
            if (one.name.starts_with('.') || one.name.ends_with('~')) continue;
            auto item = describe(where, one.name, growing);
            if (!item) continue;
            const std::string label = (*item)["label"].text;
            items.push_back({(*item)["kind"].text != "folder", said(own(g_utf8_collate_key_for_filename(label.c_str(), -1))), std::move(*item)});
        }
    }
    std::ranges::stable_sort(items, [](const Item &a, const Item &b) { return a.file != b.file ? b.file : a.order < b.order; });
    Json out;
    out.set("folder", shown(where));
    out.set("stamp", mark);
    out.set("growing", growing);
    Json &all = out.set("items", Json::array());
    for (Item &item : items) all.push(std::move(item.what));
    print(out.dump(true, false));
    // Who leaves the session in the middle of a copy leaves half of one here, and nobody sees it. Not a young one: where two computers
    // share the folder, the other may still be at it.
    if (halves) if (const auto folder = open_folder(where)) clear_leftovers(*folder, 86400);
    return 0;
}

int apps(Words words) {
    const auto path = local(words.front());
    if (!path) return tell(path.error());
    Problem wrong;
    const auto info = own(g_file_query_info(own(g_file_new_for_path(path->c_str())).get(), G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_QUERY_INFO_NONE, nullptr, wrong.at()));
    if (!info) return tell(wrong.fail().error());
    const std::string kind = said(g_file_info_get_content_type(info.get()));
    std::set<std::string> seen;
    Json out = Json::array();
    const auto add = [&](GAppInfo *app) {
        const std::string id = app ? said(g_app_info_get_id(app)) : std::string();
        if (id.empty() || seen.contains(id) || !g_app_info_should_show(app)) return;
        seen.insert(id);
        Json one;
        one.set("id", shown(id));
        one.set("name", shown(said(g_app_info_get_display_name(app))));
        out.push(std::move(one));
    };
    add(own(g_app_info_get_default_for_type(kind.c_str(), FALSE)).get());
    for (GList *all : {g_app_info_get_recommended_for_type(kind.c_str()), g_app_info_get_all_for_type(kind.c_str())}) {
        for (GList *at = all; at; at = at->next) add(static_cast<GAppInfo *>(at->data));
        g_list_free_full(all, g_object_unref);
    }
    print(out.dump(true, false));
    return 0;
}

}
