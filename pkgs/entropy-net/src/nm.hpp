// Author: etonedemid
// NetworkManager as nmcli shows it: its devices, saved connections and the networks in the air, and the few things done to them.
#pragma once
#include "bus.hpp"
#include <entropy/owned.hpp>
#include <cstdint>

namespace entropy::net {

inline constexpr std::uint32_t ethernet_type = 1, wifi_type = 2;
inline constexpr std::uint32_t state_unmanaged = 10, state_unavailable = 20, state_disconnected = 30, state_activated = 100, state_failed = 120;

struct Device {
    std::string path, name, mac;
    std::uint32_t type = 0, state = 0, ip4_reach = 0, ip6_reach = 0;
    bool external = false;                      // somebody else brought its connection up
    std::string active, id, uuid, profile;      // the active connection, its name and uuid, and the saved one behind it
    std::string ip4;                            // the object with its address
    [[nodiscard]] std::string state_name() const;
};

struct Profile {
    std::string path, id, uuid, type, ssid, interface, device;
    bool active = false, autoconnect = true;
    Value settings;                             // a{sa{sv}}
    [[nodiscard]] std::string setting(const std::string &group, const std::string &key) const { return settings[group][key].str(); }
};

struct AccessPoint {
    std::string ssid;                           // bytes
    std::uint32_t mhz = 0, flags = 0, wpa = 0, rsn = 0;
    std::uint8_t strength = 0;
    bool in_use = false;
};

struct Address {
    std::string ip, gateway;
    std::optional<std::uint32_t> prefix;
    std::vector<std::string> dns;
};

// The SECURITY column of nmcli.
std::string security_of(const AccessPoint &ap);
// nmcli's sentences for why a device gave up, and why a connection ended.
std::string_view reason_text(std::uint32_t reason);
std::string_view ending_text(std::uint32_t reason);

class Nm {
public:
    Bus bus;
    static Result<Nm> open();

    Result<bool> wifi_on();
    Result<> set_wifi(bool on);
    Result<std::vector<Device>> devices();
    Result<std::vector<Profile>> profiles();                            // every saved connection, in nmcli's order
    Result<Profile> profile(const std::string &path);
    // Where the saved connection UUID is. NetworkManager may be starting anew, and then it has another path: waits for it, at most TIME.
    Result<std::string> path_of(const std::string &uuid, Ms time);
    std::vector<AccessPoint> access_points(const Device &device);
    // A radio that was just switched on takes a moment: waits until its device can be used, at most TIME.
    void ready(const Device &device, Ms time, const std::function<bool()> &stop = {});
    // Asks for a scan and waits until it is in, at most TIME.
    void scan(const Device &device, Ms time);
    Address address(const Device &device);

    // The secrets of one group of settings, as a{sv}; empty when there are none or they are not given.
    Value secrets(const Profile &of, const std::string &group);
    Result<std::string> add(const Value &settings);                     // the new connection's path
    // Writes OF's settings back, with the secrets that it already had where the settings name none.
    Result<> update(Profile of);
    Result<> replace(const std::string &path, const Value &settings);    // exactly these
    Result<> remove(const std::string &path);
    // Brings a connection up on a device and waits. Errors are nmcli's sentences. STOP ends the wait.
    Result<> activate(const Profile &of, const Device &device, std::chrono::seconds time, const std::function<bool()> &stop = {});
    Result<> deactivate_profile(const std::string &path);
    Result<> disconnect(const Device &device);
    // Both secret groups of a connection, for keeping them over an Update.
    Value with_secrets(const Profile &of);
};

}
