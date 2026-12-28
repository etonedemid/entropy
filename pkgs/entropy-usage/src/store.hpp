// Author: etonedemid
// What this program keeps of a file it has read, so that the next refresh reads only what is new. One file for each kind, written
// whole and beside: numbers of seven bits a byte, texts with their length, a sum at the end. One that is damaged, cut or of
// another version is no store: everything is read again. The scripts' own indexes are left alone.
#pragma once
#include "hash.hpp"
#include <bit>
#include <cstdint>
#include <entropy/files.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace usage {

class Out {
    std::string bytes;
public:
    void count(std::uint64_t v) {
        for (; v >= 0x80; v >>= 7) bytes += static_cast<char>(v | 0x80);
        bytes += static_cast<char>(v);
    }
    void number(std::int64_t v) { count(static_cast<std::uint64_t>(v) << 1 ^ static_cast<std::uint64_t>(v >> 63)); }
    void whole(std::uint64_t v) { for (unsigned i = 0; i < 8; ++i) bytes += static_cast<char>(v >> (8 * i)); }
    void real(double v) { whole(std::bit_cast<std::uint64_t>(v)); }
    void text(std::string_view s) { count(s.size()); bytes += s; }
    [[nodiscard]] const std::string &all() const { return bytes; }
};

// A number that was kept as the step from the one before. A damaged one may lead anywhere, but not past the end of its type.
inline std::int64_t stepped(std::int64_t from, std::int64_t by) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(from) + static_cast<std::uint64_t>(by)); }

// Every read is checked. After one that failed the rest are zeros, and good() is false.
class In {
    std::string_view rest;
    bool fine = true;
public:
    explicit In(std::string_view bytes) : rest(bytes) {}
    std::uint64_t count() {
        std::uint64_t v = 0;
        for (unsigned shift = 0; shift < 64; shift += 7) {
            if (rest.empty()) break;
            const auto byte = static_cast<unsigned char>(rest.front());
            rest.remove_prefix(1);
            v |= std::uint64_t{byte & 0x7fU} << shift;
            if (byte < 0x80) return v;
        }
        fine = false; rest = {};
        return 0;
    }
    std::int64_t number() { const std::uint64_t v = count(); return static_cast<std::int64_t>(v >> 1 ^ (~(v & 1) + 1)); }
    std::uint64_t whole() {
        if (rest.size() < 8) { fine = false; rest = {}; return 0; }
        std::uint64_t v = 0;
        for (unsigned i = 0; i < 8; ++i) v |= std::uint64_t{static_cast<unsigned char>(rest[i])} << (8 * i);
        rest.remove_prefix(8);
        return v;
    }
    double real() { return std::bit_cast<double>(whole()); }
    std::string text() {
        const std::uint64_t n = count();
        if (n > rest.size()) { fine = false; rest = {}; return {}; }
        std::string out(rest.substr(0, n));
        rest.remove_prefix(n);
        return out;
    }
    // How many follow, each at least EACH bytes: never more than there is room for.
    std::size_t several(std::size_t each) {
        const std::uint64_t n = count();
        if (n > rest.size() / each) { fine = false; rest = {}; return 0; }
        return n;
    }
    [[nodiscard]] bool good() const { return fine; }
    [[nodiscard]] bool done() const { return fine && rest.empty(); }
};

// The bytes that were kept as KIND (a word with its version) for the time zone ZONE, or nothing.
inline constexpr std::size_t store_limit = 1U << 30U;
inline std::optional<std::string> kept_in(const std::string &path, std::string_view kind, std::string_view zone) {
    auto all = entropy::read_file(path, store_limit);
    if (!all || all->size() < 8) return std::nullopt;
    const std::string_view body = std::string_view(*all).substr(0, all->size() - 8);
    In sum(std::string_view(*all).substr(all->size() - 8));
    if (sum.whole() != quick(body)) return std::nullopt;
    In head(body);
    if (head.text() != kind || head.text() != zone || !head.good()) return std::nullopt;
    Out skipped;
    skipped.text(kind), skipped.text(zone);
    return all->substr(skipped.all().size(), body.size() - skipped.all().size());
}
inline entropy::Result<> keep_in(const std::string &path, std::string_view kind, std::string_view zone, std::string_view body) {
    Out all;
    all.text(kind), all.text(zone);
    std::string whole = all.all();
    whole += body;
    Out sum;
    sum.whole(quick(whole));
    whole += sum.all();
    auto beside = entropy::Beside::of(path, 0600);
    if (!beside) return std::unexpected(std::move(beside.error()));
    if (auto done = entropy::write_all(beside->file(), whole, path); !done) return done;
    return beside->keep();
}

}
