// Author: etonedemid
#include "nm.hpp"
#include <algorithm>
#include <array>
#include <thread>
#include <tuple>
#include <utility>

namespace entropy::net {
namespace {

const std::string service = "org.freedesktop.NetworkManager";
const std::string root = "/org/freedesktop/NetworkManager";
const std::string settings_path = "/org/freedesktop/NetworkManager/Settings";
const std::string settings_interface = "org.freedesktop.NetworkManager.Settings";
const std::string connection_interface = "org.freedesktop.NetworkManager.Settings.Connection";
const std::string device_interface = "org.freedesktop.NetworkManager.Device";
const std::string wireless_interface = "org.freedesktop.NetworkManager.Device.Wireless";
const std::string active_interface = "org.freedesktop.NetworkManager.Connection.Active";

// Of an active connection: its last state, and the reason that only says that the device knows why.
constexpr std::uint32_t ended_state = 4, ended_by_device = 3;

std::uint32_t number32(const Value &v) { return static_cast<std::uint32_t>(v.num()); }

std::vector<std::string> paths(const Value &list) {
    std::vector<std::string> out;
    for (const Value &p : list.in().items) out.push_back(p.str());
    return out;
}

}

std::string Device::state_name() const {
    switch (state) {
    case state_unmanaged: return "unmanaged";
    case state_unavailable: return "unavailable";
    case state_disconnected: return "disconnected";
    case 40: return "connecting (prepare)";
    case 50: return "connecting (configuring)";
    case 60: return "connecting (need authentication)";
    case 70: return "connecting (getting IP configuration)";
    case 80: return "connecting (checking IP connectivity)";
    case 90: return "connecting (starting secondary connections)";
    case state_activated: return external ? "connected (externally)" : "connected";
    case 110: return "deactivating";
    case state_failed: return "connection failed";
    default: return "unknown";
    }
}

std::string security_of(const AccessPoint &ap) {
    constexpr std::uint32_t psk = 0x100, eap = 0x200, sae = 0x400, owe = 0x800, owe_tm = 0x1000, suite_b = 0x2000;
    std::string out;
    auto add = [&](std::string_view word) {
        if (!out.empty()) out += ' ';
        out += word;
    };
    if ((ap.flags & 1U) && !ap.wpa && !ap.rsn) add("WEP");
    if (ap.wpa) add("WPA1");
    if (ap.rsn & (psk | eap)) add("WPA2");
    if (ap.rsn & sae) add("WPA3");
    if (ap.rsn & owe) add("OWE");
    else if (ap.rsn & owe_tm) add("OWE-TM");
    if ((ap.wpa | ap.rsn) & eap) add("802.1X");
    if (ap.rsn & suite_b) add("WPA3 802.1X");
    return out;
}

std::string_view reason_text(std::uint32_t reason) {
    switch (reason) {
    case 0: return "No reason given";
    case 2: return "Device is now managed";
    case 3: return "Device is now unmanaged";
    case 4: return "The device could not be readied for configuration";
    case 5: return "IP configuration could not be reserved (no available address, timeout, etc.)";
    case 6: return "The IP configuration is no longer valid";
    case 7: return "Secrets were required, but not provided";
    case 8: return "802.1X supplicant disconnected";
    case 9: return "802.1X supplicant configuration failed";
    case 10: return "802.1X supplicant failed";
    case 11: return "802.1X supplicant took too long to authenticate";
    case 15: return "DHCP client failed to start";
    case 16: return "DHCP client error";
    case 17: return "DHCP client failed";
    case 18: return "Shared connection service failed to start";
    case 19: return "Shared connection service failed";
    case 35: return "Necessary firmware for the device may be missing";
    case 36: return "The device was removed";
    case 37: return "NetworkManager went to sleep";
    case 38: return "The device's active connection disappeared";
    case 39: return "Device disconnected by user or client";
    case 40: return "Carrier/link changed";
    case 42: return "The supplicant is now available";
    case 50: return "A dependency of the connection failed";
    case 53: return "The Wi-Fi network could not be found";
    case 54: return "A secondary connection of the base connection failed";
    case 60: return "New connection activation was enqueued";
    case 64: return "A duplicate IP address was detected";
    case 65: return "The selected IP method is not supported";
    case 73: return "The device is unmanaged because networking is disabled or the system is suspended";
    case 78: return "Networking was disabled";
    default: return "Unknown error";
    }
}
std::string_view ending_text(std::uint32_t reason) {
    switch (reason) {
    case 1: return "The connection was disconnected";
    case 2: return "Disconnected by user";
    case ended_by_device: return "The base network connection was interrupted";
    case 5: return "The VPN service returned invalid configuration";
    case 6: return "The connection attempt timed out";
    case 9: return "No valid secrets";
    case 10: return "Invalid secrets";
    case 11: return "The connection was removed";
    case 12: return "Master connection failed";
    case 14: return "The device disappeared";
    default: return "Unknown reason";
    }
}

Result<Nm> Nm::open() {
    auto bus = Bus::system();
    if (!bus) return std::unexpected(std::move(bus.error()));
    Nm nm{std::move(*bus)};
    auto here = nm.bus.call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner", {Value::string(service)}, Ms(2000));
    if (!here || here->empty() || !here->front().truth()) return fail("Error: NetworkManager is not running.");
    return nm;
}

Result<bool> Nm::wifi_on() {
    auto on = bus.get(service, root, service, "WirelessEnabled");
    if (!on) return std::unexpected(std::move(on.error()));
    return on->truth();
}
Result<> Nm::set_wifi(bool on) {
    auto done = bus.set(service, root, service, "WirelessEnabled", Value::boolean(on));
    if (!done) return fail("Error: failed to set Wi-Fi: " + message_of(done.error()));
    return {};
}

Result<std::vector<Device>> Nm::devices() {
    auto list = bus.call(service, root, service, "GetAllDevices", {}, Ms(5000));
    if (!list || list->empty()) return fail("cannot list the network devices");
    std::vector<Device> out;
    for (const std::string &path : paths(list->front())) {
        auto p = bus.all(service, path, device_interface);
        if (!p) continue;       // gone meanwhile
        Device d;
        d.path = path;
        d.name = (*p)["Interface"].str();
        d.mac = (*p)["HwAddress"].str();
        d.type = number32((*p)["DeviceType"]);
        d.state = number32((*p)["State"]);
        d.ip4_reach = number32((*p)["Ip4Connectivity"]);
        d.ip6_reach = number32((*p)["Ip6Connectivity"]);
        d.ip4 = (*p)["Ip4Config"].str();
        d.active = (*p)["ActiveConnection"].str();
        if (d.active.size() > 1)
            if (auto a = bus.all(service, d.active, active_interface)) {
                d.id = (*a)["Id"].str();
                d.uuid = (*a)["Uuid"].str();
                d.profile = (*a)["Connection"].str();
                d.external = number32((*a)["StateFlags"]) & 0x80U;
            }
        out.push_back(std::move(d));
    }
    // nmcli's order: the busiest first, then by name.
    std::ranges::stable_sort(out, [](const Device &a, const Device &b) {
        auto rank = [](const Device &d) { return d.state == state_activated ? (d.external ? 1 : 0) : d.state > state_disconnected ? 2 : d.state == state_disconnected ? 3 : d.state == state_unavailable ? 4 : 5; };
        return std::pair(rank(a), a.name) < std::pair(rank(b), b.name);
    });
    return out;
}

Result<Profile> Nm::profile(const std::string &path) {
    auto got = bus.call(service, path, connection_interface, "GetSettings", {}, Ms(5000));
    if (!got) return std::unexpected(std::move(got.error()));
    if (got->empty()) return fail("an empty answer");
    Profile p;
    p.path = path;
    p.settings = std::move(got->front());
    p.id = p.setting("connection", "id");
    p.uuid = p.setting("connection", "uuid");
    p.type = p.setting("connection", "type");
    p.interface = p.setting("connection", "interface-name");
    if (const Value *group = p.settings.find("connection"))
        if (const Value *v = group->find("autoconnect")) p.autoconnect = v->truth();
    p.ssid = p.setting("802-11-wireless", "ssid");
    return p;
}

Result<std::string> Nm::path_of(const std::string &uuid, Ms time) {
    const Deadline deadline(time);
    for (;;) {
        auto got = bus.call(service, settings_path, settings_interface, "GetConnectionByUuid", {Value::string(uuid)}, Ms(3000));
        if (got && !got->empty()) return got->front().str();
        if (got) return fail("an empty answer");
        // Its own errors are answers. The bus's own say that it is not there.
        if (!got.error().text.starts_with("org.freedesktop.DBus.") || deadline.over()) return std::unexpected(std::move(got.error()));
        std::this_thread::sleep_for(Ms(100));
    }
}

Result<std::vector<Profile>> Nm::profiles() {
    auto list = bus.call(service, settings_path, settings_interface, "ListConnections", {}, Ms(5000));
    if (!list || list->empty()) return fail("cannot list the saved connections");
    std::vector<Profile> out;
    for (const std::string &path : paths(list->front()))
        if (auto p = profile(path)) out.push_back(std::move(*p));
    auto devices_now = devices();
    if (devices_now)
        for (const Device &d : *devices_now)
            for (Profile &p : out)
                if (p.path == d.profile) p.active = true, p.device = d.name;
    std::ranges::stable_sort(out, [](const Profile &a, const Profile &b) { return std::tuple(!a.active, a.id, a.path) < std::tuple(!b.active, b.id, b.path); });
    return out;
}

std::vector<AccessPoint> Nm::access_points(const Device &device) {
    std::vector<AccessPoint> out;
    auto list = bus.call(service, device.path, wireless_interface, "GetAllAccessPoints", {}, Ms(5000));
    if (!list || list->empty()) return out;
    const std::string active = bus.get(service, device.path, wireless_interface, "ActiveAccessPoint").value_or(Value{}).str();
    for (const std::string &path : paths(list->front())) {
        auto p = bus.all(service, path, "org.freedesktop.NetworkManager.AccessPoint");
        if (!p) continue;
        out.push_back({(*p)["Ssid"].str(), number32((*p)["Frequency"]), number32((*p)["Flags"]), number32((*p)["WpaFlags"]), number32((*p)["RsnFlags"]),
                       static_cast<std::uint8_t>((*p)["Strength"].num()), path == active});
    }
    // nmcli's order: the strongest first.
    std::ranges::stable_sort(out, [](const AccessPoint &a, const AccessPoint &b) { return a.strength > b.strength; });
    return out;
}

void Nm::ready(const Device &device, Ms time, const std::function<bool()> &stop) {
    const Deadline deadline(time);
    while (!deadline.over() && !(stop && stop())) {
        auto state = bus.get(service, device.path, device_interface, "State");
        if (!state || state->num() != state_unavailable) return;
        std::this_thread::sleep_for(Ms(50));
    }
}
void Nm::scan(const Device &device, Ms time) {
    auto last = [&] { return bus.get(service, device.path, wireless_interface, "LastScan").value_or(Value{}).num(); };
    const auto before = last();
    // Refused while one runs already, which is then waited for, or by a device that cannot.
    if (!bus.call(service, device.path, wireless_interface, "RequestScan", {Value::array("{sv}")}, Ms(5000)) && device.state < state_disconnected) return;
    const Deadline deadline(time);
    while (!deadline.over() && last() == before) std::this_thread::sleep_for(Ms(100));
}

Address Nm::address(const Device &device) {
    Address out;
    if (device.ip4.size() <= 1) return out;
    auto p = bus.all(service, device.ip4, "org.freedesktop.NetworkManager.IP4Config");
    if (!p) return out;
    out.gateway = (*p)["Gateway"].str();
    if (const auto &list = (*p)["AddressData"].items; !list.empty()) {
        out.ip = list.front()["address"].str();
        out.prefix = number32(list.front()["prefix"]);
    }
    for (const Value &server : (*p)["NameserverData"].items) out.dns.push_back(server["address"].str());
    return out;
}

Value Nm::secrets(const Profile &of, const std::string &group) {
    auto got = bus.call(service, of.path, connection_interface, "GetSecrets", {Value::string(group)}, Ms(25000));
    if (!got || got->empty()) return Value::array("{sv}");
    const Value *found = got->front().find(group);
    return found ? *found : Value::array("{sv}");
}

Value Nm::with_secrets(const Profile &of) {
    Value settings = of.settings;
    for (const std::string group : {"802-11-wireless-security", "802-1x"}) {
        Value *mine = settings.find(group);
        if (!mine) continue;
        for (const Value &e : secrets(of, group).items)
            if (e.items.size() == 2 && !mine->find(e.items.front().text)) mine->set(e.items.front().text, e.items.back().in());
    }
    return settings;
}

Result<std::string> Nm::add(const Value &settings) {
    auto got = bus.call(service, settings_path, settings_interface, "AddConnection", {settings});
    if (!got) return fail("Error: Failed to add connection: " + message_of(got.error()));
    if (got->empty()) return fail("Error: Failed to add connection");
    return got->front().str();
}
Result<> Nm::replace(const std::string &path, const Value &settings) {
    auto got = bus.call(service, path, connection_interface, "Update", {settings});
    if (!got) return fail("Error: Failed to modify connection: " + message_of(got.error()));
    return {};
}
Result<> Nm::update(Profile of) { return replace(of.path, with_secrets(of)); }
Result<> Nm::remove(const std::string &path) {
    auto got = bus.call(service, path, connection_interface, "Delete");
    if (!got) return fail("Error: Connection deletion failed: " + message_of(got.error()));
    return {};
}

Result<> Nm::activate(const Profile &of, const Device &device, std::chrono::seconds time, const std::function<bool()> &stop) {
    for (const std::string &rule : {"interface='" + device_interface + "',path='" + device.path + "'", "interface='" + active_interface + "'"})
        if (auto w = bus.watch("type='signal',member='StateChanged'," + rule); !w) return w;
    const std::string hint = "\nHint: use 'journalctl -xe NM_CONNECTION=" + of.uuid + " + NM_DEVICE=" + device.name + "' to get more details.";
    auto got = bus.call(service, root, service, "ActivateConnection", {Value::path(of.path), Value::path(device.path), Value::path("/")});
    if (!got || got->empty()) return fail("Error: Connection activation failed: " + (got ? std::string() : message_of(got.error())) + hint);
    const std::string active = got->front().str();
    // Two say why it ended: the device, when it failed itself, and the connection.
    std::optional<std::uint32_t> gave_up, ended;
    const Deadline deadline(time);
    auto hear = [&](Ms wait) {
        while (!deadline.over()) {
            const auto signal = bus.next(wait);
            if (!signal) return;
            const auto &args = signal->args;
            if (signal->path == device.path && args.size() == 3 && number32(args.at(0)) == state_failed) gave_up = number32(args.at(2));
            if (signal->path == active && args.size() == 2 && number32(args.at(0)) == ended_state) ended = number32(args.at(1));
        }
    };
    for (;;) {
        hear(Ms(100));
        if (stop && stop()) return fail("cancelled");
        auto state = bus.get(service, active, active_interface, "State");
        if (state && state->num() == 2) return {};
        if (!state || state->num() == ended_state) {
            hear(Ms(200));      // the last word may still be on its way
            if (auto here = bus.get(service, root, service, "Version"); !here && !ended && !gave_up) return fail("Error: NetworkManager is not running.");
            std::string_view why = "Unknown error";
            if (ended && *ended != ended_by_device) why = ending_text(*ended);
            else if (gave_up) why = reason_text(*gave_up);
            else if (ended) why = ending_text(*ended);
            return fail("Error: Connection activation failed: " + std::string(why) + hint);
        }
        if (deadline.over()) return fail("Error: Timeout expired (" + std::to_string(time.count()) + " seconds)" + hint);
    }
}

Result<> Nm::deactivate_profile(const std::string &path) {
    auto list = bus.get(service, root, service, "ActiveConnections");
    if (!list) return std::unexpected(std::move(list.error()));
    for (const std::string &active : paths(*list))
        if (auto connection = bus.get(service, active, active_interface, "Connection"); connection && connection->str() == path) {
            auto done = bus.call(service, root, service, "DeactivateConnection", {Value::path(active)}, Ms(3000));
            if (!done) return std::unexpected(std::move(done.error()));
        }
    return {};
}
Result<> Nm::disconnect(const Device &device) {
    auto done = bus.call(service, device.path, device_interface, "Disconnect");
    if (!done) return fail("Error: Device '" + device.name + "' disconnecting failed: " + message_of(done.error()));
    return {};
}

}
