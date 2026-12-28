// Author: etonedemid
// One question to a provider. curl speaks TLS; the address and the headers, a token among them, reach it through a file in memory
// that has no name, never as arguments. As urllib in the scripts: HTTP/1.1, no redirects, ten seconds of silence at most and
// thirty in all, and an answer of one MiB.
#include "usage.hpp"

using namespace entropy;

namespace usage {
namespace {

// A header with something in it that ends a line would be two. The scripts' library refuses it as well.
bool plain(std::string_view text) {
    for (char c : text) if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7f) return false;
    return true;
}
std::string in_quotes(std::string_view text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out += "\"\n";
}

}

Answered ask(const std::string &address, const std::vector<std::pair<std::string, std::string>> &headers) {
    Answered out;
    std::string settings = "url = " + in_quotes(address);
    for (const auto &[name, value] : headers) {
        if (!plain(name) || !plain(value)) return out;
        settings += "header = " + in_quotes(name + ": " + value);
    }
    constexpr std::size_t body_limit = 1U << 20U;
    // The number of the answer comes behind the body, after a line of our own.
    settings += "header = \"Accept-Encoding: identity\"\nheader = \"Connection: close\"\nhttp1.1\nsilent\nproto = \"=https\"\nconnect-timeout = 10\nspeed-limit = 1\nspeed-time = 10\nmax-time = 30\n"
                "max-filesize = 1048576\nwrite-out = \"\\n%{http_code} %header{retry-after}\"\n";
    const Deadline whole(seconds(29));
    // curl would take ALL_PROXY as well, which the scripts' library does not look at for an address of https.
    auto got = run({.words = {"curl", "--disable", "--config", "-"}, .time = seconds(35), .input = std::move(settings), .environment = {"ALL_PROXY=", "all_proxy="}, .answer = true, .limit = body_limit + 4096});
    if (!got) { out.transport = !whole.over(); return out; }
    std::string_view text = got->text;
    const std::size_t end = text.rfind('\n');
    if (end == std::string_view::npos) { out.transport = true; return out; }
    const std::string_view last = text.substr(end + 1);
    const int status = entropy::number<int>(last.substr(0, 3)).value_or(0);
    // Too much, cut short, or no HTTP at all: something is there, and what it says does not count.
    const bool useless = got->code == 8 || got->code == 18 || got->code == 61 || got->code == 63 || got->code == 1 || got->code == 3 || (got->code == 56 && status) || (got->code == 28 && whole.over());
    if (status >= 300) {
        out.status = status;
        if (last.size() > 4) out.retry_after = strip(last.substr(4));
        return out;
    }
    if (got->code != 0) { out.transport = !useless; return out; }
    if (end > body_limit) return out;
    out.body = Json::parse(clean(text.substr(0, end)));
    return out;
}

}
