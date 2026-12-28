// Author: etonedemid
// entropy-network-status, -band, -password, -qr and -signal.
#include "shared.hpp"
#include <entropy/text.hpp>
#include <algorithm>
#include <set>
#include <sys/prctl.h>

namespace entropy::net {

void private_memory() { ::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0); }

namespace {

void print_status() {
    const auto route = route_to(std::string(internet));
    if (!route) return out("disconnected\t\t\t\n");
    if (!is_wireless(route->device)) return out("ethernet\t" + route->device + "\t\t\n");
    auto nm = Nm::open();
    std::vector<Device> devices = nm ? nm->devices().value_or(std::vector<Device>()) : std::vector<Device>();
    const Device *device = device_named(devices, route->device);
    if (!device || device->state != state_activated) return out("disconnected\t\t\t\n");
    std::string strength;
    for (const AccessPoint &ap : nm->access_points(*device))
        if (ap.in_use) {
            strength = std::to_string(ap.strength);
            break;
        }
    const auto link = wifi_link(route->device);
    const std::string freq = link && link->connected ? frequency_text(*link) : "";
    out("wifi\t" + plain(device->id.empty() ? route->device : device->id) + "\t" + strength + "\t" + freq + "\n");
}

void print_portal(Nm &nm, const std::string &v4, const std::string &v6) {
    if (v4.empty() && v6.empty()) return;
    const auto devices = nm.devices();
    if (!devices) return;
    std::string v6_portal;
    for (const Device &d : *devices) {
        if (d.state_name() != "connected" || (d.type != wifi_type && d.type != ethernet_type)) continue;
        // 2 is NetworkManager's "portal".
        if (d.name == v4 && d.ip4_reach == 2) return line("portal_iface\t" + d.name);
        if (d.name == v6 && d.ip6_reach == 2) v6_portal = d.name;
    }
    if (!v6_portal.empty()) line("portal_iface\t" + v6_portal);
}

void print_verbose() {
    const auto route = route_to(std::string(internet));
    const auto route6 = route_to("2606:4700:4700::1111");
    if (route || route6)
        if (auto nm = Nm::open()) print_portal(*nm, route ? route->device : "", route6 ? route6->device : "");
    if (!route) return;
    const std::string &iface = route->device;
    line("iface\t" + iface);
    line("ip\t" + route->source);
    line("prefix\t" + prefix_of(iface));
    line("gateway\t" + route->gateway);
    const std::string folder = "/sys/class/net/" + iface;
    for (const std::string counter : {"rx_bytes", "tx_bytes"})
        if (exists(folder + "/statistics/" + counter)) line(counter + "\t" + small_file(folder + "/statistics/" + counter).value_or(""));
    if (is_wireless(iface)) {
        line("type\twifi");
        if (const auto link = wifi_link(iface)) {
            line("ssid\t" + (link->connected ? escaped_ssid(link->ssid) : ""));
            line("signal_dbm\t" + (link->dbm ? std::to_string(*link->dbm) : ""));
            line("freq\t" + (link->connected ? frequency_text(*link) : ""));
            line("bitrate\t" + (link->tx ? bitrate_text(*link->tx) : std::string(" ")));
        }
    } else {
        line("type\tethernet");
        for (const std::string what : {"speed", "duplex"})
            if (exists(folder + "/" + what)) line(what + "\t" + small_file(folder + "/" + what).value_or(""));
    }
    std::vector<std::string> hosts;
    if (!route->gateway.empty()) hosts.push_back(route->gateway);
    hosts.emplace_back(internet);
    const auto times = pings(hosts);
    if (!route->gateway.empty()) line("router_ping_ms\t" + times.front());
    line("internet_ping_ms\t" + times.back());
}

std::optional<Device> connected_wifi(Nm &nm) {
    if (auto devices = nm.devices())
        for (const Device &d : *devices)
            if (d.type == wifi_type && d.state_name() == "connected") return d;       // not one that somebody else brought up
    return std::nullopt;
}

// Every band the name is on, low to high, with the one in use.
std::string available_bands(Nm &nm, const Device &device, const std::string &ssid, std::string_view current) {
    std::set<std::string_view> found;
    if (!current.empty()) found.insert(current);
    for (const AccessPoint &ap : nm.access_points(device))
        if (ap.ssid == ssid && !band_of(ap.mhz).empty()) found.insert(band_of(ap.mhz));
    std::string list;
    for (std::string_view band : found) {       // "2.4", "5", "6": the order of the letters is the order of the numbers
        if (!list.empty()) list += ' ';
        list += band;
    }
    return list;
}

// Does NetworkManager use iwd for this device? Nothing: it cannot be told.
std::optional<bool> backend_is_iwd(Bus &bus, const std::string &device) {
    auto owner = bus.call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner", {Value::string("net.connman.iwd")}, Ms(2000));
    if (!owner || owner->empty()) return std::nullopt;
    if (!owner->front().truth()) return false;
    auto objects = bus.call("net.connman.iwd", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", {}, Ms(2000));
    if (!objects || objects->empty()) return std::nullopt;
    for (const Value &object : objects->front().items) {
        if (object.items.size() != 2) return std::nullopt;
        const Value &interfaces = object.items.back();
        if (interfaces["net.connman.iwd.Device"]["Name"].str() != device) continue;
        const std::string network = interfaces["net.connman.iwd.Station"]["ConnectedNetwork"].str();
        if (!network.empty() && network != "/") return true;
    }
    return false;
}

}

Result<std::optional<Band>> band_status() {
    auto nm = Nm::open();
    if (!nm) return std::unexpected(std::move(nm.error()));
    const auto device = connected_wifi(*nm);
    if (!device) return std::nullopt;
    const auto link = wifi_link(device->name);
    if (!link || link->ssid.empty()) return std::nullopt;
    Band band;
    band.current = band_of(link->mhz);
    band.available = available_bands(*nm, *device, link->ssid, band.current);
    if (!device->profile.empty())
        if (auto saved = nm->profile(device->profile)) band.selected = band_from_nm(saved->setting("802-11-wireless", "band"));
    return band;
}

Result<> set_band(const std::string &target) {
    auto nm = Nm::open();
    if (!nm) return std::unexpected(std::move(nm.error()));
    const auto device = connected_wifi(*nm);
    if (!device) return fail("Error: no connected Wi-Fi device.");
    if (device->profile.empty()) return fail("Error: no active Wi-Fi connection profile.");
    auto saved = nm->profile(device->profile);
    if (!saved) return fail("Error: no active Wi-Fi connection profile.");
    std::string desired(band_to_nm(target));
    if (target != "auto") {
        const auto iwd = backend_is_iwd(nm->bus, device->name);
        if (!iwd) return fail("Error: could not determine the active Wi-Fi backend.");
        if (*iwd) return fail("Error: Wi-Fi band pinning is not supported with NetworkManager's iwd backend.");
        const auto link = wifi_link(device->name);
        const std::string bands = " " + (link ? available_bands(*nm, *device, link->ssid, band_of(link->mhz)) : std::string()) + " ";
        if (!bands.contains(" " + target + " ")) return fail("Error: " + target + "GHz is not available on this network.");
    }
    const std::string previous = saved->setting("802-11-wireless", "band");
    if (previous == desired) return {};
    auto pin = [&](const std::string &band) -> Result<> {
        auto now = nm->profile(saved->path);
        if (!now) return std::unexpected(std::move(now.error()));
        Value *wireless = now->settings.find("802-11-wireless");
        if (!wireless) return fail("Error: no Wi-Fi settings.");
        if (band.empty()) wireless->erase("band");
        else wireless->set("band", Value::string(band));
        return nm->update(std::move(*now));
    };
    if (auto done = pin(desired); !done) return done;
    // A band counts from the next association. A radio that cannot come up there goes back.
    if (!nm->activate(*saved, *device, std::chrono::seconds(90))) {
        (void)pin(previous);
        (void)nm->activate(*saved, *device, std::chrono::seconds(90));
        return fail("Error: could not connect on " + target + "; reverted to previous band.");
    }
    return {};
}

std::expected<std::string, Refusal> password_of(const std::string &interface) {
    private_memory();
    auto nm = Nm::open();
    if (!nm) return std::unexpected(Refusal{nm.error().text, 8});
    const auto devices = nm->devices();
    const Device *device = devices ? device_named(*devices, interface) : nullptr;
    if (!device) return std::unexpected(Refusal{"Error: Device '" + interface + "' not found.", 10});
    if (device->profile.empty()) return std::unexpected(Refusal{"No active Wi-Fi connection"});
    auto saved = nm->profile(device->profile);
    if (!saved) return std::unexpected(Refusal{"No active Wi-Fi connection"});
    const std::string management = saved->setting("802-11-wireless-security", "key-mgmt");
    if (management.contains("eap") || management.contains("ieee8021x")) return std::unexpected(Refusal{"Enterprise Wi-Fi has no shareable password"});
    Value secrets = saved->settings.find("802-11-wireless-security") ? nm->secrets(*saved, "802-11-wireless-security") : Value::array("{sv}");
    std::string word = secrets["psk"].str();
    if (management.empty() || management == "none") {
        // WEP is key-mgmt "none" and a wep-key.
        word = secrets["wep-key0"].str();
        if (word.empty()) return std::unexpected(Refusal{"This network has no password"});
    }
    if (word.empty()) return std::unexpected(Refusal{"Could not read the Wi-Fi password"});
    return word;
}

int status(const Words &args) {
    const std::string option = args.empty() ? "" : args.front();
    if (!option.empty() && option != "--verbose") return complain("Usage: entropy-network-status [--verbose]", 2);
    if (option.empty()) print_status();
    else print_verbose();
    return 0;
}

int band(const Words &args) {
    if (args.empty()) {
        const auto found = band_status();
        if (!found) return complain(found.error().text, 8);     // nmcli's number for it
        if (const auto &now = *found) {
            line("band\t" + now->current);
            line("available\t" + now->available);
            if (!now->selected.empty()) line("selected\t" + now->selected);
        }
        return 0;
    }
    if (args.size() > 1 || (args.front() != "auto" && args.front() != "2.4" && args.front() != "5" && args.front() != "6"))
        return complain("Usage: entropy-network-band [auto|2.4|5|6]");
    if (auto done = set_band(args.front()); !done) return complain(done.error().text);
    return 0;
}

int password(const Words &args) {
    if (args.empty() || args.front().empty()) return complain("Usage: entropy-network-password <interface>");
    const auto word = password_of(args.front());
    if (!word) return complain(word.error().text, word.error().code);
    // Standard output is a pipe to the caller: the secret is in no argument of any program.
    line(*word);
    return 0;
}

int qr(const Words &args) {
    private_memory();
    std::string interface;
    bool meta = false;
    for (const std::string &a : args)
        if (a == "--meta") meta = true;
        else interface = a;
    auto nm = Nm::open();
    if (!nm) return complain(nm.error().text, 8);
    const auto devices = nm->devices();
    if (interface.empty()) {
        // The device of the way out, which is what the panel describes; else the first Wi-Fi that is connected.
        const auto route = route_to(std::string(internet));
        if (route && is_wireless(route->device)) interface = route->device;
        else if (devices)
            for (const Device &d : *devices)
                if (d.type == wifi_type && d.state == state_activated) {
                    interface = d.name;
                    break;
                }
    }
    if (interface.empty()) return complain("No active Wi-Fi connection");
    const Device *device = devices ? device_named(*devices, interface) : nullptr;
    if (!device) return complain("Error: Device '" + interface + "' not found.", 10);
    auto saved = device->profile.empty() ? Result<Profile>(std::unexpected(Error{})) : nm->profile(device->profile);
    if (!saved) return complain("No active Wi-Fi connection");
    const std::string &ssid = saved->ssid;
    const std::string management = saved->setting("802-11-wireless-security", "key-mgmt");
    if (ssid.empty()) return complain("Could not read the Wi-Fi name");
    if (management.contains("eap") || management.contains("ieee8021x")) return complain("Enterprise Wi-Fi cannot be shared with a password QR code");
    const Value secrets = saved->settings.find("802-11-wireless-security") ? nm->secrets(*saved, "802-11-wireless-security") : Value::array("{sv}");
    std::string word = secrets["psk"].str(), security = "nopass";
    if (!management.empty() && management != "none") {
        if (word.empty()) return complain("Could not read the Wi-Fi password");
        security = "WPA";
    } else if (!secrets["wep-key0"].str().empty()) {
        word = secrets["wep-key0"].str();
        security = "WEP";
    }
    auto escape = [](const std::string &value) {
        std::string escaped;
        for (char c : value) {
            if (c == '\\' || c == ';' || c == ',' || c == ':') escaped += '\\';
            escaped += c;
        }
        return escaped;
    };
    std::string payload = "WIFI:T:" + security + ";S:" + escape(ssid) + ";P:" + escape(word) + ";";
    const Value &hidden = saved->settings["802-11-wireless"]["hidden"];
    if (hidden.truth()) payload += "H:true;";
    payload += ";";
    if (meta) line("meta\t" + interface + "\t" + security + "\t" + plain(ssid));
    // Through a pipe to qrencode: the password is in no argument.
    auto drawn = run({.words = {"qrencode", "--type", "ASCII", "--margin", "4", "--output", "-"}, .input = payload, .answer = true, .complain = true});
    if (!drawn) return complain(drawn.error().text);
    if (drawn->code) return drawn->code;
    // Two characters to a module.
    std::string matrix;
    for (std::string_view row : lines(drawn->text)) {
        for (std::size_t column = 0; column < row.size(); column += 2) matrix += row.substr(column, 2).contains('#') ? '1' : '0';
        matrix += '\n';
    }
    out(matrix);
    return 0;
}

// The list that the network panel asked nmcli for: who is in use, and how strong.
int signal_list(const Words &args) {
    auto nm = Nm::open();
    if (!nm) return complain(nm.error().text, 8);
    const std::string name = args.empty() ? "" : args.front();
    const auto devices = nm->devices();
    const Device *device = devices ? device_named(*devices, name) : nullptr;
    if (!device || device->type != wifi_type) return complain("Error: Device '" + name + "' not found.", 10);
    for (const AccessPoint &ap : nm->access_points(*device)) line(std::string(ap.in_use ? "*" : " ") + ":" + std::to_string(ap.strength));
    return 0;
}

}
