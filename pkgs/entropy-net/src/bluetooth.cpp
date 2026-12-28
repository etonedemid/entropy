// Author: etonedemid
// entropy-bluetooth and entropy-bluetooth-power, speaking to BlueZ and /dev/rfkill themselves.
// The rfkill soft block is the state: it is kept over a restart, and BlueZ follows it.
#include "bus.hpp"
#include "common.hpp"
#include "kernel.hpp"
#include <entropy/text.hpp>
#include "uuids.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <thread>

namespace entropy::net {
namespace {

constexpr std::string_view usage = R"(Usage: entropy bluetooth [--json] <command> [args...]

  status [--json]                         Show Bluetooth adapter power and connected devices
  on | off | toggle [--json]              Turn Bluetooth on, off, or toggle it
  list [--connected] [--paired] [--all] [--json]
                                          List known and discovered Bluetooth devices
  scan [--timeout <sec>] [--all] [--json] Scan for nearby Bluetooth devices (default: 6s)
  info <device> [--json]                  Show details for a device (name or MAC address)
  pair <device> [--json]                  Pair, trust, and connect to a device
  connect <device> [--json]               Connect to a device (name or MAC address)
  disconnect <device> [--json]            Disconnect a device (name or MAC address)
  forget <device> [--json]                Disconnect and remove a paired device
  trust | untrust <device> [--json]       Trust or untrust a device
)";

const std::string bluez = "org.bluez";
const std::string adapter_interface = "org.bluez.Adapter1";
const std::string device_interface = "org.bluez.Device1";

struct Object {
    std::string path;
    Value interfaces;
};
// What BlueZ has, by path: hci0 comes first and is the default controller. Empty when it does not answer.
std::vector<Object> objects(Bus &bus, Ms time = Ms(2000)) {
    std::vector<Object> out;
    auto got = bus.call(bluez, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", {}, time);
    if (!got || got->empty()) return out;
    for (Value &entry : got->front().items)
        if (entry.items.size() == 2) out.push_back({entry.items.front().text, std::move(entry.items.back())});
    std::ranges::sort(out, {}, &Object::path);
    return out;
}
bool powered(Bus &bus) {
    return std::ranges::any_of(objects(bus), [](const Object &o) { return o.interfaces[adapter_interface]["Powered"].truth(); });
}

std::chrono::milliseconds power_wait() {
    const std::string set = environment("ENTROPY_BLUETOOTH_POWER_WAIT_SECONDS", 32);
    double seconds = set.empty() ? 2.0 : number<double>(set).value_or(2.0);
    if (std::isnan(seconds)) seconds = 2.0;
    return Ms(static_cast<long>(std::clamp(seconds, 0.0, 60.0) * 1000));
}
bool wait_powered(Bus &bus, bool wanted) {
    const Deadline deadline(power_wait());
    for (;;) {
        if (powered(bus) == wanted) return true;
        if (deadline.over()) return false;
        std::this_thread::sleep_for(Ms(wanted ? 100 : 150));
    }
}

Result<> power_on(Bus &bus) {
    // No /dev/rfkill, or not for us: then nothing holds the adapter back that we could lift, and BlueZ is asked all the same.
    const auto lifted = set_switch(std::nullopt, rfkill_bluetooth, false);
    // Usually all it takes: bluetoothd powers the adapter up once the block is gone. Not one that was switched off without it.
    if (wait_powered(bus, true)) return {};
    for (const Object &o : objects(bus))
        if (o.interfaces.find(adapter_interface)) {
            (void)bus.set(bluez, o.path, adapter_interface, "Powered", Value::boolean(true));
            break;
        }
    if (wait_powered(bus, true)) return {};
    return fail("entropy-bluetooth-power: adapter did not come up" + (lifted ? "" : " (" + lifted.error().text + ")"));
}
// The controllers' own switches, not the whole class: a laptop's platform switch would take the adapter off the bus.
Result<> power_off() {
    auto list = switches();
    if (!list) return std::unexpected(std::move(list.error()));
    bool any = false;
    for (const Switch &s : *list) {
        if (s.type != rfkill_bluetooth || !s.name.starts_with("hci")) continue;
        any = true;
        if (auto done = set_switch(s.id, s.type, true); !done) return done;
    }
    if (any) return {};
    return set_switch(std::nullopt, rfkill_bluetooth, true);
}

struct Stop {
    int code;
    std::string text;
};
using Done = std::expected<void, Stop>;
std::unexpected<Stop> usage_error(std::string text) { return std::unexpected(Stop{2, std::move(text)}); }
std::unexpected<Stop> broke(std::string text) { return std::unexpected(Stop{1, std::move(text)}); }

bool is_address(std::string_view text) {
    text = trim(text);
    if (text.size() != 17) return false;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (i % 3 == 2 ? text[i] != ':' && text[i] != '-' : hex_digit(text[i]) < 0) return false;
    return true;
}
std::string plain_address(std::string_view text) {
    std::string out_(trim(text));
    for (char &c : out_) c = c == '-' ? ':' : to_upper(c);
    return out_;
}
bool is_uuid(std::string_view text) {
    if (text.size() != 36) return false;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (i == 8 || i == 13 || i == 18 || i == 23 ? text[i] != '-' : hex_digit(text[i]) < 0) return false;
    return true;
}
std::string trimmed(const std::string &text) { return std::string(trim(std::string_view(text))); }

struct Controller {
    std::string path, address, name, alias;
    bool preferred = false, powered = false, discoverable = false, pairable = false, discovering = false;
};
std::vector<Controller> controllers(const std::vector<Object> &all) {
    std::vector<Controller> out_;
    for (const Object &o : all) {
        const Value *a = o.interfaces.find(adapter_interface);
        if (!a) continue;
        Controller c{o.path, plain_address((*a)["Address"].str()), trimmed((*a)["Name"].str()), trimmed((*a)["Alias"].str()), out_.empty(),
                     (*a)["Powered"].truth(), (*a)["Discoverable"].truth(), (*a)["Pairable"].truth(), (*a)["Discovering"].truth()};
        if (c.name.empty()) c.name = c.alias;
        if (c.alias.empty()) c.alias = c.name;
        out_.push_back(std::move(c));
    }
    return out_;
}

struct Peer {
    std::string path, address, name, alias, label, icon;
    bool paired = false, bonded = false, trusted = false, blocked = false, connected = false;
    std::optional<int> rssi, battery;
    std::vector<std::string> profiles;
};

// The devices of the default controller, as bluetoothctl lists them.
std::vector<Peer> peers(const std::vector<Object> &all) {
    std::vector<Peer> out_;
    const auto adapters = controllers(all);
    if (adapters.empty()) return out_;
    const std::string under = adapters.front().path + "/";
    for (const Object &o : all) {
        const Value *d = o.interfaces.find(device_interface);
        if (!d || !o.path.starts_with(under)) continue;
        Peer p;
        p.path = o.path;
        p.address = plain_address((*d)["Address"].str());
        p.name = trimmed((*d)["Name"].str());
        p.alias = trimmed((*d)["Alias"].str());
        p.icon = trimmed((*d)["Icon"].str());
        p.paired = (*d)["Paired"].truth();
        p.bonded = (*d)["Bonded"].truth();
        p.trusted = (*d)["Trusted"].truth();
        p.blocked = (*d)["Blocked"].truth();
        p.connected = (*d)["Connected"].truth();
        if (const Value *rssi = d->find("RSSI")) p.rssi = static_cast<int>(rssi->num());
        if (const Value *level = o.interfaces["org.bluez.Battery1"].find("Percentage")) p.battery = static_cast<int>(level->num());
        for (const Value &u : (*d)["UUIDs"].items) {
            const std::string name = uuid_name(u.str());
            if (std::ranges::find(p.profiles, name) == p.profiles.end()) p.profiles.push_back(name);
        }
        // bluetoothctl's list of devices shows the alias: the name of one that has none.
        if (p.name.empty() && !is_address(p.alias)) p.name = p.alias;
        if (p.alias.empty()) p.alias = p.name.empty() ? p.address : p.name;
        p.label = !p.name.empty() ? p.name : p.alias;
        out_.push_back(std::move(p));
    }
    return out_;
}

bool has_human_name(const Peer &p) {
    const std::string_view candidate = trim(std::string_view(p.name.empty() ? p.alias : p.name));
    return !candidate.empty() && !is_address(candidate) && !is_uuid(candidate);
}

enum class Only { all, named, connected, known };
std::vector<Peer> listed(const std::vector<Object> &all, Only which) {
    auto list = peers(all);
    std::erase_if(list, [&](const Peer &p) {
        if (which == Only::connected) return !p.connected;
        if (which == Only::known) return !p.paired && !p.trusted;
        return which == Only::named && !p.connected && !p.paired && !p.trusted && !has_human_name(p);
    });
    std::ranges::sort(list, [](const Peer &a, const Peer &b) {
        auto key = [](const Peer &p) { return std::tuple(!p.connected, !(p.paired || p.trusted), lower_all(p.label), p.address); };
        return key(a) < key(b);
    });
    return list;
}

Json peer_json(const Peer &p) {
    Json j = Json::object();
    j.set("address", p.address);
    j.set("name", p.name);
    j.set("alias", p.alias);
    j.set("label", p.label);
    j.set("icon", p.icon);
    j.set("paired", p.paired);
    j.set("bonded", p.bonded);
    j.set("trusted", p.trusted);
    j.set("blocked", p.blocked);
    j.set("connected", p.connected);
    j.set("rssi", p.rssi ? Json(*p.rssi) : Json());
    j.set("battery", p.battery ? Json(*p.battery) : Json());
    Json profiles = Json::array();
    for (const std::string &name : p.profiles) profiles.push(Json(name));
    j.set("profiles", std::move(profiles));
    return j;
}
Json controller_json(const Controller &c) {
    Json j = Json::object();
    j.set("address", c.address);
    j.set("name", c.name);
    j.set("alias", c.alias);
    j.set("default", c.preferred);
    j.set("powered", c.powered);
    j.set("discoverable", c.discoverable);
    j.set("pairable", c.pairable);
    j.set("discovering", c.discovering);
    return j;
}
void json_line(const Json &value) { line(value.dump(true, false)); }

Done print_status(Bus &bus, bool as_json) {
    const auto all = objects(bus, Ms(5000));
    const auto adapters = controllers(all);
    const bool on = std::ranges::any_of(adapters, &Controller::powered);
    const auto connected = on ? listed(all, Only::connected) : std::vector<Peer>();
    if (as_json) {
        Json j = Json::object();
        j.set("available", !adapters.empty());
        j.set("powered", on);
        j.set("power", on ? "on" : "off");
        j.set("controller", adapters.empty() ? Json() : controller_json(adapters.front()));
        Json list = Json::array(), devices = Json::array();
        for (const Controller &c : adapters) list.push(controller_json(c));
        for (const Peer &p : connected) devices.push(peer_json(p));
        j.set("controllers", std::move(list));
        j.set("connected", std::move(devices));
        json_line(j);
        return {};
    }
    if (adapters.empty()) return say("Bluetooth:   unavailable (no Bluetooth adapter found)"), Done();
    say(std::string("Power:       ") + (on ? "on" : "off"));
    say("Controller:  " + adapters.front().alias + " (" + adapters.front().address + ")");
    if (adapters.front().discovering) say("Scanning:    yes");
    if (connected.empty()) return say("Connected:   none"), Done();
    for (std::size_t i = 0; i < connected.size(); ++i) {
        const Peer &p = connected.at(i);
        const std::string battery = p.battery ? ", " + std::to_string(*p.battery) + "%" : "";
        say((i == 0 ? "Connected:   " : "             ") + p.label + " (" + p.address + battery + ")");
    }
    return {};
}

void print_list(const std::vector<Peer> &list, bool as_json) {
    if (as_json) {
        Json j = Json::array();
        for (const Peer &p : list) j.push(peer_json(p));
        return json_line(j);
    }
    if (list.empty()) return say("No Bluetooth devices found.");
    say(padded("", 2) + " " + padded("NAME", 28) + " " + padded("ADDRESS", 17) + "  BATTERY  STATUS");
    for (const Peer &p : list) {
        std::string battery = p.battery ? std::to_string(*p.battery) + "%" : "-";
        battery.insert(0, battery.size() < 7 ? 7 - battery.size() : 0, ' ');
        std::vector<std::string_view> flags;
        if (p.connected) flags.emplace_back("connected");
        else if (p.paired) flags.emplace_back("paired");
        if (p.trusted && !p.connected) flags.emplace_back("trusted");
        if (p.blocked) flags.emplace_back("blocked");
        std::string status;
        for (std::string_view f : flags) (status += status.empty() ? "" : ", ") += f;
        say(padded(p.connected ? "*" : " ", 2) + " " + padded(p.label, 28, 28) + " " + padded(p.address, 17) + "  " + battery + "  " +
             (status.empty() ? "discovered" : status));
    }
}

void print_info(const Peer &p, bool as_json) {
    if (as_json) return json_line(peer_json(p));
    say("Name:        " + p.label);
    say("Address:     " + p.address);
    if (!p.icon.empty()) say("Type:        " + p.icon);
    say(std::string("Connected:   ") + (p.connected ? "yes" : "no"));
    say(std::string("Paired:      ") + (p.paired ? "yes" : "no"));
    say(std::string("Trusted:     ") + (p.trusted ? "yes" : "no"));
    if (p.blocked) say("Blocked:     yes");
    if (p.battery) say("Battery:     " + std::to_string(*p.battery) + "%");
    if (p.rssi) say("RSSI:        " + std::to_string(*p.rssi) + " dBm");
    if (!p.profiles.empty()) {
        std::string all;
        for (const std::string &name : p.profiles) (all += all.empty() ? "" : ", ") += name;
        say("Profiles:    " + all);
    }
}

// The device a word names, and whether BlueZ knows it.
std::expected<std::pair<Peer, bool>, Stop> resolve(Bus &bus, const std::string &query) {
    const std::string raw = trimmed(query);
    if (raw.empty()) return usage_error("device name must not be empty");
    const auto all = objects(bus, Ms(5000));
    if (is_address(raw)) {
        const std::string address = plain_address(raw);
        for (Peer &p : peers(all))
            if (p.address == address) return std::pair(std::move(p), true);
        Peer unknown;
        unknown.address = unknown.alias = unknown.label = address;
        return std::pair(std::move(unknown), false);
    }
    const std::string wanted = lower_all(raw);
    const auto devices = listed(all, Only::all);
    for (const bool exactly : {true, false}) {
        std::vector<Peer> found;
        for (const Peer &p : devices) {
            const std::array<std::string, 3> names{lower_all(p.name), lower_all(p.alias), lower_all(p.label)};
            if (std::ranges::any_of(names, [&](const std::string &n) { return exactly ? n == wanted : n.contains(wanted); })) found.push_back(p);
        }
        if (found.size() == 1) return std::pair(std::move(found.front()), true);
        if (found.size() > 1) {
            std::string choices;
            for (const Peer &p : found) (choices += choices.empty() ? "" : ", ") += plain(p.label) + " (" + p.address + ")";
            return broke((exactly ? "multiple Bluetooth devices match '" + query + "': " : "ambiguous Bluetooth device '" + query + "'; matches: ") + choices);
        }
    }
    return broke("Bluetooth device '" + query + "' not found (run `entropy bluetooth scan` first)");
}
std::optional<Peer> read_peer(Bus &bus, const std::string &address) {
    for (Peer &p : peers(objects(bus, Ms(5000))))
        if (p.address == address) return std::move(p);
    return std::nullopt;
}

Done ensure_powered(Bus &bus) {
    const auto adapters = controllers(objects(bus, Ms(5000)));
    if (adapters.empty()) return broke("no Bluetooth adapter found");
    if (std::ranges::any_of(adapters, &Controller::powered)) return {};
    if (auto done = power_on(bus); !done) return broke(done.error().text);
    return {};
}

// One call of BlueZ's on a device; nothing: it took longer than TIME.
Done device_call(Bus &bus, const Peer &p, const std::string &member, std::string_view doing, Ms time) {
    auto got = bus.call(bluez, p.path, device_interface, member, {}, time);
    if (got || got.error().code == ETIMEDOUT) return {};        // the caller looks at what came of it
    const std::size_t space = got.error().text.find(' ');
    return broke("Failed to " + std::string(doing) + ": " + (space == std::string::npos ? got.error().text : got.error().text.substr(0, space) + " " + message_of(got.error())));
}

// Pairing with an agent of our own, which agrees for this one device. Without it BlueZ has nobody to ask.
Done pair(Bus &bus, const Peer &p) {
    const std::string agent = "/org/entropy/net/agent";
    auto answer = [path = p.path](std::string_view member, const std::vector<Value> &args) {
        if (member == "Release" || member == "Cancel") return true;
        if (member.starts_with("Display")) return true;
        // A code that would have to be typed here cannot be.
        if (member == "RequestPinCode" || member == "RequestPasskey") return false;
        return !args.empty() && args.front().str() == path;
    };
    if (auto done = bus.serve(agent, answer); !done) return broke(done.error().text);
    (void)bus.call(bluez, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", {Value::path(agent), Value::string("NoInputNoOutput")}, Ms(5000));
    auto got = bus.call_serving(bluez, p.path, device_interface, "Pair", Ms(20000), {});
    if (!got && got.error().code != ETIMEDOUT) {
        const std::string &text = got.error().text;
        return broke("Failed to pair: " + text.substr(0, text.find(' ')));
    }
    if (!got) (void)bus.call(bluez, p.path, device_interface, "CancelPairing", {}, Ms(2000));
    return {};
}

Done device_action(Bus &bus, const std::string &action, const Words &args, bool as_json) {
    Words given = args;
    if (!given.empty() && given.front() == "--") given.erase(given.begin());
    if (given.size() != 1) return usage_error("Usage: entropy bluetooth " + action + " <device>");
    auto found = resolve(bus, given.front());
    if (!found) return std::unexpected(found.error());
    auto &[device, known] = *found;
    const std::string address = device.address, label = plain(device.label);
    auto gone = [&] { return broke("Device " + address + " not available"); };
    auto trust = [&](bool on) -> Done {
        if (auto done = bus.set(bluez, device.path, device_interface, "Trusted", Value::boolean(on)); !done)
            return broke("Failed to set " + address + (on ? " trust: " : " untrust: ") + done.error().text.substr(0, done.error().text.find(' ')));
        return {};
    };
    auto report = [&](const Peer &p, std::string_view what) {
        if (as_json) json_line(peer_json(p));
        else say(std::string(what) + " " + p.label + " (" + address + ")");
    };

    if (action == "info") {
        if (!known) return broke("Bluetooth device '" + address + "' not available");
        print_info(device, as_json);
        return {};
    }
    if (action == "disconnect") {
        if (!known) return gone();
        if (auto done = device_call(bus, device, "Disconnect", "disconnect", Ms(10000)); !done) return done;
        auto now = read_peer(bus, address);
        if (now && now->connected) return broke("timed out disconnecting " + label + " (" + address + ")");
        if (!now) device.connected = false;
        report(now ? *now : device, "Disconnected");
        return {};
    }
    if (action == "trust" || action == "untrust") {
        if (!known) return gone();
        if (auto done = trust(action == "trust"); !done) return done;
        const auto now = read_peer(bus, address);
        report(now ? *now : device, action == "trust" ? "Trusted" : "Untrusted");
        return {};
    }
    if (auto on = ensure_powered(bus); !on) return on;
    if (!known) return gone();
    if (action == "forget") {
        if (device.connected) (void)device_call(bus, device, "Disconnect", "disconnect", Ms(10000));
        const auto adapter = device.path.substr(0, device.path.rfind('/'));
        if (auto done = bus.call(bluez, adapter, adapter_interface, "RemoveDevice", {Value::path(device.path)}, Ms(10000)); !done)
            return broke("Failed to remove device: " + done.error().text.substr(0, done.error().text.find(' ')));
        if (!as_json) return say("Forgot " + label + " (" + address + ")"), Done();
        Json which = Json::object(), j = Json::object();
        which.set("address", address);
        which.set("label", label);
        j.set("forgotten", std::move(which));
        json_line(j);
        return {};
    }
    if (action == "pair") {
        if (!device.paired) {
            if (auto done = pair(bus, device); !done) return done;
            const auto after = read_peer(bus, address);
            if (!after || !after->paired) return broke("timed out pairing with " + label + " (" + address + ")");
        }
        if (auto done = trust(true); !done) return done;
    } else if (device.paired && !device.trusted) (void)trust(true);
    if (auto done = device_call(bus, device, "Connect", "connect", Ms(20000)); !done) return done;
    const auto now = read_peer(bus, address);
    if (!now || !now->connected) return broke("timed out connecting to " + label + " (" + address + ")");
    report(*now, action == "pair" ? "Paired and connected" : "Connected");
    return {};
}

Done command_scan(Bus &bus, const Words &args, bool as_json) {
    int seconds = 6;
    bool unnamed = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string &word = args.at(i);
        if (word == "--timeout") {
            if (i + 1 >= args.size()) return usage_error("--timeout requires seconds (1..60)");
            std::string_view digits = trim(std::string_view(args.at(++i)));
            if (digits.starts_with('+')) digits.remove_prefix(1);
            const auto given = number<int>(digits);
            if (!given) return usage_error("invalid --timeout '" + args.at(i) + "' (expected integer seconds)");
            if (*given < 1 || *given > 60) return usage_error("--timeout must be between 1 and 60 seconds");
            seconds = *given;
        } else if (word == "--all") unnamed = true;
        else return usage_error("unknown option '" + word + "'");
    }
    if (auto on = ensure_powered(bus); !on) return on;
    const auto adapters = controllers(objects(bus, Ms(5000)));
    if (adapters.empty()) return broke("no Bluetooth adapter found");
    const std::string &adapter = adapters.front().path;
    if (auto done = bus.call(bluez, adapter, adapter_interface, "StartDiscovery", {}, Ms(10000)); !done && !done.error().text.starts_with("org.bluez.Error.InProgress"))
        return broke("Failed to start discovery: " + done.error().text.substr(0, done.error().text.find(' ')));
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    // The search ends before the devices are read, as it did when bluetoothctl left.
    (void)bus.call(bluez, adapter, adapter_interface, "StopDiscovery", {}, Ms(5000));
    print_list(listed(objects(bus, Ms(5000)), unnamed ? Only::all : Only::named), as_json);
    return {};
}

Done dispatch(const std::string &command, const Words &rest, bool as_json) {
    static constexpr std::array<std::string_view, 13> known{"status", "on", "off", "toggle", "list", "scan", "info", "pair", "connect", "disconnect", "forget", "trust", "untrust"};
    if (std::ranges::find(known, command) == known.end()) return usage_error("unknown command '" + command + "'\n\n" + std::string(usage));
    auto opened = Bus::system();
    if (!opened) return broke(opened.error().text);
    Bus &bus = *opened;
    const bool double_dash_only = rest.empty() || (rest.size() == 1 && rest.front() == "--");
    if (command == "status") {
        if (!double_dash_only) return usage_error("Usage: entropy bluetooth status [--json]");
        return print_status(bus, as_json);
    }
    if (command == "on" || command == "off" || command == "toggle") {
        if (!double_dash_only) return usage_error("Usage: entropy bluetooth " + command + " [--json]");
        const bool on = command == "toggle" ? !powered(bus) : command == "on";
        if (auto done = on ? power_on(bus) : power_off(); !done) return broke(done.error().text);
        if (!on) (void)wait_powered(bus, false);
        if (as_json) return print_status(bus, true);
        say(std::string("Bluetooth ") + (on ? "on" : "off"));
        return {};
    }
    if (command == "list") {
        bool connected = false, paired = false, unnamed = false;
        for (const std::string &word : rest)
            if (word == "--connected") connected = true;
            else if (word == "--paired") paired = true;
            else if (word == "--all") unnamed = true;
            else return usage_error("unknown option '" + word + "'");
        auto list = listed(objects(bus, Ms(5000)), connected ? Only::connected : paired ? Only::known : unnamed ? Only::all : Only::named);
        if (connected && paired) std::erase_if(list, [](const Peer &p) { return !p.paired && !p.trusted; });
        print_list(list, as_json);
        return {};
    }
    if (command == "scan") return command_scan(bus, rest, as_json);
    return device_action(bus, command, rest, as_json);
}

}

int bluetooth(const Words &argv) {
    const auto first_two = std::span(argv).first(std::min<std::size_t>(argv.size(), 2));
    const bool help = std::ranges::any_of(first_two, [](const std::string &a) { return a == "-h" || a == "--help"; });
    if (help && std::ranges::find(first_two, "--") == first_two.end()) return out(usage), 0;
    bool as_json = false, after_dash = false, skip = false;
    Words args;
    for (const std::string &word : argv) {
        if (skip) skip = false;
        else if (!after_dash && word == "--") after_dash = true;
        else if (!after_dash && word == "--timeout") skip = true;
        else if (!after_dash && word == "--json") {
            as_json = true;
            continue;
        }
        args.push_back(word);
    }
    const std::string command = args.empty() ? "status" : args.front();
    const Words rest(args.begin() + (args.empty() ? 0 : 1), args.end());
    const Done done = dispatch(command, rest, as_json);
    return done ? 0 : complain("entropy-bluetooth: " + done.error().text, done.error().code);
}

int bluetooth_power(const Words &args) {
    const std::string what = args.empty() ? "" : args.front();
    if (what != "on" && what != "off" && what != "toggle" && what != "is-on") return complain("Usage: entropy-bluetooth-power <on|off|toggle|is-on>");
    auto bus = Bus::system();
    if (what == "is-on") return bus && powered(*bus) ? 0 : 1;
    // Without a bus the block can still be lifted and laid.
    const bool on = what == "on" || (what == "toggle" && !(bus && powered(*bus)));
    if (on && !bus) {
        (void)set_switch(std::nullopt, rfkill_bluetooth, false);
        return complain("entropy-bluetooth-power: adapter did not come up (" + bus.error().text + ")");
    }
    const auto done = on ? power_on(*bus) : power_off();
    return done ? 0 : complain(done.error().text);
}

}
