// Author: etonedemid
// Netlink by hand: every message and attribute is taken apart with its length checked. rfkill and ping are a few bytes each.
#include "kernel.hpp"
#include "common.hpp"
#include <entropy/files.hpp>
#include <entropy/text.hpp>
#include <arpa/inet.h>
#include <linux/if_addr.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <linux/genetlink.h>
#include <linux/rfkill.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <sys/socket.h>

namespace entropy::net {
namespace {

using Buffer = std::vector<std::byte>;
constexpr std::size_t dump_limit = 4U << 20U;

constexpr std::size_t aligned(std::size_t n) { return (n + 3) & ~std::size_t{3}; }

template <class T> void put(Buffer &to, const T &value) {
    static_assert(std::is_trivially_copyable_v<T>);
    const std::size_t at = to.size();
    to.resize(at + aligned(sizeof(T)));
    std::ranges::copy(std::bit_cast<std::array<std::byte, sizeof(T)>>(value), std::span(to).subspan(at).begin());
}
void put_attribute(Buffer &to, std::uint16_t type, Bytes value) {
    put(to, nlattr{static_cast<std::uint16_t>(NLA_HDRLEN + value.size()), type});
    const std::size_t at = to.size();
    to.resize(at + aligned(value.size()));
    std::ranges::copy(value, std::span(to).subspan(at).begin());
}
template <class T> void put_value(Buffer &to, std::uint16_t type, const T &value) { put_attribute(to, type, std::bit_cast<std::array<std::byte, sizeof(T)>>(value)); }

// Sends one request and reads all that answers it. An error from the kernel is the result's error.
Result<std::vector<Buffer>> ask(int family, std::uint16_t type, std::uint16_t flags, const Buffer &payload) {
    Fd fd(::socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, family));
    if (!fd) return failed(errno, "cannot talk to the kernel");
    Buffer request;
    put(request, nlmsghdr{static_cast<std::uint32_t>(NLMSG_HDRLEN + payload.size()), type, static_cast<std::uint16_t>(NLM_F_REQUEST | flags), 1, 0});
    request.insert(request.end(), payload.begin(), payload.end());
    if (::send(fd.get(), request.data(), request.size(), 0) < 0) return failed(errno, "cannot ask the kernel");
    Deadline deadline(std::chrono::milliseconds(2000));
    std::vector<Buffer> answers;
    std::size_t total = 0;
    for (;;) {
        pollfd ends{fd.get(), POLLIN, 0};
        const int n = ::poll(&ends, 1, deadline.left());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return fail("the kernel does not answer");
        Buffer part(1U << 16U);
        const ssize_t got = ::recv(fd.get(), part.data(), part.size(), 0);
        if (got < 0) return failed(errno, "cannot hear the kernel");
        part.resize(static_cast<std::size_t>(got));
        if ((total += part.size()) > dump_limit) return fail("the kernel's answer is too long");
        bool done = got == 0 || !(flags & NLM_F_DUMP);
        for (const Message &m : messages(part)) {
            if (m.type == NLMSG_DONE) done = true;
            if (m.type == NLMSG_ERROR) {
                const int code = -take<int>(m.body).value_or(-EIO);
                if (code) return failed(code, "the kernel says");
                done = true;
            }
        }
        answers.push_back(std::move(part));
        if (done) return answers;
    }
}

std::string address_text(int family, Bytes value) {
    std::array<char, INET6_ADDRSTRLEN> text{};
    if (value.size() != (family == AF_INET ? 4U : 16U) || !::inet_ntop(family, value.data(), text.data(), text.size())) return {};
    return std::string(text.data());
}
std::string name_of(unsigned int index) {
    std::array<char, IF_NAMESIZE> name{};
    return ::if_indextoname(index, name.data()) ? std::string(name.data()) : std::string();
}

Result<std::vector<Buffer>> generic(std::uint16_t family, std::uint8_t command, std::uint16_t flags, const Buffer &attrs) {
    Buffer payload;
    put(payload, genlmsghdr{command, 0, 0});
    payload.insert(payload.end(), attrs.begin(), attrs.end());
    return ask(NETLINK_GENERIC, family, flags, payload);
}
// The attributes of each generic message of family FAMILY in ANSWERS.
std::vector<std::vector<Attribute>> replies(const std::vector<Buffer> &answers, std::uint16_t family) {
    std::vector<std::vector<Attribute>> all;
    for (const Buffer &part : answers)
        for (const Message &m : messages(part))
            if (m.type == family && m.body.size() >= GENL_HDRLEN) all.push_back(attributes(m.body.subspan(GENL_HDRLEN)));
    return all;
}

}

std::vector<Message> messages(Bytes bytes) {
    std::vector<Message> list;
    while (auto header = take<nlmsghdr>(bytes)) {
        if (header->nlmsg_len < NLMSG_HDRLEN || header->nlmsg_len > bytes.size()) break;
        list.push_back({header->nlmsg_type, bytes.subspan(NLMSG_HDRLEN, header->nlmsg_len - NLMSG_HDRLEN)});
        bytes = bytes.subspan(std::min(bytes.size(), aligned(header->nlmsg_len)));
    }
    return list;
}
std::vector<Attribute> attributes(Bytes bytes) {
    std::vector<Attribute> list;
    while (auto header = take<nlattr>(bytes)) {
        if (header->nla_len < NLA_HDRLEN || header->nla_len > bytes.size()) break;
        list.push_back({static_cast<std::uint16_t>(header->nla_type & NLA_TYPE_MASK), bytes.subspan(NLA_HDRLEN, static_cast<std::size_t>(header->nla_len - NLA_HDRLEN))});
        bytes = bytes.subspan(std::min(bytes.size(), aligned(header->nla_len)));
    }
    return list;
}
std::optional<Bytes> attribute(const std::vector<Attribute> &list, std::uint16_t type) {
    for (const Attribute &a : list)
        if (a.type == type) return a.value;
    return std::nullopt;
}

std::optional<Route> route_to(const std::string &address) {
    const int family = address.contains(':') ? AF_INET6 : AF_INET;
    std::array<std::byte, 16> where{};
    if (::inet_pton(family, address.c_str(), where.data()) != 1) return std::nullopt;
    const std::size_t length = family == AF_INET ? 4 : 16;
    rtmsg request{};
    request.rtm_family = static_cast<unsigned char>(family);
    request.rtm_dst_len = static_cast<unsigned char>(length * 8);
    request.rtm_flags = RTM_F_LOOKUP_TABLE;
    Buffer payload;
    put(payload, request);
    put_attribute(payload, RTA_DST, Bytes(where).first(length));
    auto answers = ask(NETLINK_ROUTE, RTM_GETROUTE, 0, payload);
    if (!answers) return std::nullopt;
    for (const Buffer &part : *answers)
        for (const Message &m : messages(part)) {
            if (m.type != RTM_NEWROUTE || m.body.size() < aligned(sizeof(rtmsg))) continue;
            Route route;
            for (const Attribute &a : attributes(m.body.subspan(aligned(sizeof(rtmsg))))) {
                if (a.type == RTA_OIF) route.device = name_of(take<std::uint32_t>(a.value).value_or(0));
                if (a.type == RTA_GATEWAY) route.gateway = address_text(family, a.value);
                if (a.type == RTA_PREFSRC) route.source = address_text(family, a.value);
            }
            if (!route.device.empty()) return route;
        }
    return std::nullopt;
}

std::string prefix_of(const std::string &device) {
    const unsigned int index = ::if_nametoindex(device.c_str());
    ifaddrmsg request{};
    request.ifa_family = AF_INET;
    Buffer payload;
    put(payload, request);
    auto answers = ask(NETLINK_ROUTE, RTM_GETADDR, NLM_F_DUMP, payload);
    if (!answers || !index) return {};
    for (const Buffer &part : *answers)
        for (const Message &m : messages(part))
            if (auto address = take<ifaddrmsg>(m.body); m.type == RTM_NEWADDR && address && address->ifa_index == index && address->ifa_family == AF_INET)
                return std::to_string(address->ifa_prefixlen);
    return {};
}

std::string ssid_of(Bytes elements) {
    while (elements.size() >= 2) {
        const auto id = std::to_integer<unsigned>(elements[0]), length = std::to_integer<unsigned>(elements[1]);
        if (length + 2U > elements.size()) break;
        if (id == 0) return length <= 32 ? text_of_bytes(elements.subspan(2, length)) : std::string();
        elements = elements.subspan(length + 2U);
    }
    return {};
}

std::optional<Link> wifi_link(const std::string &device) {
    const std::uint32_t index = ::if_nametoindex(device.c_str());
    if (!index) return std::nullopt;
    Buffer wanted;
    constexpr std::array<char, 8> family_name{'n', 'l', '8', '0', '2', '1', '1', '\0'};
    put_attribute(wanted, CTRL_ATTR_FAMILY_NAME, std::as_bytes(std::span(family_name)));
    auto found = generic(GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0, wanted);
    if (!found) return std::nullopt;
    std::uint16_t family = 0;
    for (const auto &list : replies(*found, GENL_ID_CTRL))
        if (auto id = attribute(list, CTRL_ATTR_FAMILY_ID)) family = take<std::uint16_t>(*id).value_or(0);
    if (!family) return std::nullopt;

    Buffer on;
    put_value(on, NL80211_ATTR_IFINDEX, index);
    auto scan = generic(family, NL80211_CMD_GET_SCAN, NLM_F_DUMP, on);
    if (!scan) return std::nullopt;
    Link link;
    Buffer station = on;
    for (const auto &list : replies(*scan, family)) {
        auto bss = attribute(list, NL80211_ATTR_BSS);
        if (!bss) continue;
        const auto inner = attributes(*bss);
        auto state = attribute(inner, NL80211_BSS_STATUS);
        if (!state || take<std::uint32_t>(*state) != std::uint32_t{NL80211_BSS_STATUS_ASSOCIATED}) continue;
        link.connected = true;
        if (auto v = attribute(inner, NL80211_BSS_FREQUENCY)) link.mhz = take<std::uint32_t>(*v).value_or(0);
        if (auto v = attribute(inner, NL80211_BSS_FREQUENCY_OFFSET)) link.offset = take<std::uint32_t>(*v).value_or(0);
        if (auto v = attribute(inner, NL80211_BSS_INFORMATION_ELEMENTS)) link.ssid = ssid_of(*v);
        if (link.ssid.empty())
            if (auto v = attribute(inner, NL80211_BSS_BEACON_IES)) link.ssid = ssid_of(*v);
        if (auto v = attribute(inner, NL80211_BSS_BSSID); v && v->size() == 6) put_attribute(station, NL80211_ATTR_MAC, *v);
        break;
    }
    if (!link.connected) return link;
    auto info = generic(family, NL80211_CMD_GET_STATION, 0, station);
    if (!info) return link;
    for (const auto &list : replies(*info, family)) {
        auto numbers = attribute(list, NL80211_ATTR_STA_INFO);
        if (!numbers) continue;
        const auto inner = attributes(*numbers);
        if (auto v = attribute(inner, NL80211_STA_INFO_SIGNAL))
            if (auto dbm = take<std::int8_t>(*v)) link.dbm = *dbm;
        if (auto v = attribute(inner, NL80211_STA_INFO_TX_BITRATE)) {
            const auto rate = attributes(*v);
            if (auto big = attribute(rate, NL80211_RATE_INFO_BITRATE32)) link.tx = take<std::uint32_t>(*big);
            else if (auto small = attribute(rate, NL80211_RATE_INFO_BITRATE))
                if (auto value = take<std::uint16_t>(*small)) link.tx = *value;
        }
    }
    return link;
}

std::string escaped_ssid(std::string_view ssid) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string shown;
    for (std::size_t i = 0; i < ssid.size(); ++i) {
        const char c = ssid[i];
        const auto byte = static_cast<unsigned char>(c);
        if (byte > ' ' && byte < 0x7f && c != '\\') shown += c;
        else if (c == ' ' && i != 0 && i + 1 != ssid.size()) shown += c;
        else (((shown += "\\x") += digits[byte >> 4U]) += digits[byte & 15U]);
    }
    return shown;
}
std::string frequency_text(const Link &link) { return std::to_string(link.mhz) + "." + std::to_string(link.offset); }
std::string bitrate_text(std::uint32_t tx) { return std::to_string(tx / 10) + "." + std::to_string(tx % 10) + " MBit/s"; }

Result<std::vector<Switch>> switches() {
    Fd fd(::open("/dev/rfkill", O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (!fd) return failed(errno, "cannot open /dev/rfkill");
    std::vector<Switch> list;
    while (list.size() < 256) {
        std::array<std::byte, RFKILL_EVENT_SIZE_V1> raw{};
        const ssize_t got = ::read(fd.get(), raw.data(), raw.size());
        if (got < 0 && errno == EINTR) continue;
        if (got != static_cast<ssize_t>(raw.size())) break;
        const auto event = take<rfkill_event>(raw);
        if (!event || event->op != RFKILL_OP_ADD) continue;
        const std::uint32_t id = event->idx;
        list.push_back({id, event->type, small_file("/sys/class/rfkill/rfkill" + std::to_string(id) + "/name").value_or("")});
    }
    return list;
}
Result<> set_switch(std::optional<std::uint32_t> id, std::uint8_t type, bool block) {
    Fd fd(::open("/dev/rfkill", O_WRONLY | O_CLOEXEC | O_APPEND));
    if (!fd) return failed(errno, "cannot open /dev/rfkill");
    rfkill_event event{};
    event.idx = id.value_or(0);
    event.type = id ? std::uint8_t{0} : type;
    event.op = id ? RFKILL_OP_CHANGE : RFKILL_OP_CHANGE_ALL;
    event.soft = block ? 1 : 0;
    if (::write(fd.get(), &event, RFKILL_EVENT_SIZE_V1) != RFKILL_EVENT_SIZE_V1) return failed(errno, "cannot switch the radio");
    return {};
}

std::string ping_time(std::uint64_t us) {
    auto two = [](std::uint64_t n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    auto three = [&](std::uint64_t n) { return (n < 100 ? "0" : "") + two(n); };
    if (us >= 100000 - 50) return std::to_string((us + 500) / 1000);
    if (us >= 10000 - 5) return std::to_string((us + 50) / 1000) + "." + std::to_string((us + 50) % 1000 / 100);
    if (us >= 1000) return std::to_string((us + 5) / 1000) + "." + two((us + 5) % 1000 / 10);
    return "0." + three(us);
}

namespace {
// Where the kernel gives no ping socket (net.ipv4.ping_group_range), ping itself is asked.
std::string ping_program(const std::string &host) {
    auto answer = run({.words = {"ping", "-n", "-c", "1", "-W", "1", host}, .time = std::chrono::milliseconds(3000), .environment = {"LC_ALL=C"}, .answer = true});
    if (!answer) return {};
    for (std::string_view text : lines(answer->text)) {
        const std::size_t at = text.find("time=") != std::string_view::npos ? text.find("time=") : text.find("time<");
        if (at == std::string_view::npos) continue;
        const std::string_view rest = text.substr(at + 5);
        return std::string(rest.substr(0, rest.find(' ')));
    }
    return {};
}
}

std::vector<std::string> pings(const std::vector<std::string> &hosts) {
    using Clock = std::chrono::steady_clock;
    std::vector<std::string> times(hosts.size());
    std::vector<Fd> sockets;
    std::vector<pollfd> waiting;
    std::vector<Clock::time_point> sent;
    for (const std::string &host : hosts) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        Fd fd(::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_ICMP));
        if (!fd && (errno == EACCES || errno == EPERM || errno == EPROTONOSUPPORT)) {
            for (std::size_t i = 0; i < hosts.size(); ++i) times.at(i) = ping_program(hosts.at(i));
            return times;
        }
        std::array<std::byte, 64> echo{};       // 8 bytes of header, 56 of data, as ping sends
        echo[0] = std::byte{ICMP_ECHO};
        echo[7] = std::byte{1};                 // the sequence number; the kernel adds the id and the checksum
        sent.push_back(Clock::now());
        const bool gone = fd && ::inet_pton(AF_INET, host.c_str(), &to.sin_addr) == 1
                          && ::sendto(fd.get(), echo.data(), echo.size(), 0, reinterpret_cast<const sockaddr *>(&to), sizeof to) == static_cast<ssize_t>(echo.size());
        waiting.push_back({gone ? fd.get() : -1, POLLIN, 0});
        sockets.push_back(std::move(fd));
    }
    Deadline deadline(std::chrono::milliseconds(1000));
    while (std::ranges::any_of(waiting, [](const pollfd &p) { return p.fd >= 0; })) {
        const int n = ::poll(waiting.data(), waiting.size(), deadline.left());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (std::size_t i = 0; i < waiting.size(); ++i) {
            pollfd &p = waiting.at(i);
            if (p.fd < 0 || !p.revents) continue;
            std::array<std::byte, 128> reply{};
            const ssize_t got = ::recv(p.fd, reply.data(), reply.size(), 0);
            if (got >= 8 && reply[0] == std::byte{ICMP_ECHOREPLY}) {
                const auto took = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - sent.at(i)).count();
                times.at(i) = ping_time(static_cast<std::uint64_t>(std::max<long long>(took, 0)));
            }
            if (got >= 0 || errno != EINTR) p.fd = -1;
        }
    }
    return times;
}

}
