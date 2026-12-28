// Author: etonedemid
// Opening files: a launcher starts its program, anything else opens in its own. GIO starts them, as it does for the file managers.
#include "desk.hpp"
#include "entry.hpp"

using namespace entropy;

namespace desk {

namespace {

// What starts over the bus is only a message until the bus has it.
void started() {
    const auto bus = own(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr));
    if (!bus) return;
    const Turn turn;
    g_dbus_connection_flush(bus.get(), nullptr, [](GObject *of, GAsyncResult *got, gpointer to) {
        (void)g_dbus_connection_flush_finish(G_DBUS_CONNECTION(of), got, nullptr);
        static_cast<const Turn *>(to)->end();
    }, const_cast<Turn *>(&turn));
    turn.run(std::chrono::milliseconds(5000));
}

std::string address_of(const std::string &path) { return said(own(g_file_get_uri(own(g_file_new_for_path(path.c_str())).get()))); }

Result<> open_address(const std::string &address) {
    Problem wrong;
    if (!g_app_info_launch_default_for_uri(address.c_str(), nullptr, wrong.at())) return wrong.fail();
    return {};
}

Result<> start(const std::string &path) {
    if (!exists(path)) return fail(is_link(path) ? "it points to " + link_text(path) + ", which is gone" : "it is gone");
    const auto launcher = Launcher::of(path);
    if (launcher) {
        const auto may = trusted(path);
        if (!may) return std::unexpected(may.error());
        if (*may) {
            if (launcher->word("Type") == "Link") return open_address(launcher->address());
            const std::string program = launcher->word("TryExec"), where = launcher->word("Path");
            if (!program.empty() && !own(g_find_program_in_path(program.c_str()))) return fail(std::string(base_name(program)) + " is not installed");
            if (!where.empty() && !is_folder(where)) return fail("its folder is gone: " + where);
            const auto app = own(g_desktop_app_info_new_from_filename(path.c_str()));
            if (!app) return fail("its program is not installed");
            Problem wrong;
            if (!g_app_info_launch_uris(G_APP_INFO(app.get()), nullptr, nullptr, wrong.at())) return wrong.fail();
            return {};
        }
    }
    return open_address(address_of(path));
}

}

int open(Words words) {
    Troubles bad;
    for (const std::string &word : words) {
        auto path = local(word);
        Result<> done = path ? start(*path) : std::unexpected(path.error());
        if (!done) bad.push_back({path ? std::string(base_name(*path)) : word, done.error().text});
    }
    started();
    return tell(bad);
}

int open_with(Words words) {
    const auto app = own(g_desktop_app_info_new(words.front().c_str()));
    if (!app) return tell(Error{words.front() + " is not installed"});
    GList *all = nullptr;
    std::vector<std::string> addresses;
    for (const std::string &word : words.subspan(1)) {
        const auto path = local(word);
        if (!path) return tell(path.error());
        addresses.push_back(address_of(*path));
    }
    for (std::string &address : addresses) all = g_list_append(all, address.data());
    Problem wrong;
    const bool good = g_app_info_launch_uris(G_APP_INFO(app.get()), all, nullptr, wrong.at());
    g_list_free(all);
    if (!good) return tell(wrong.fail().error());
    started();
    return 0;
}

}
