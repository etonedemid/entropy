// Author: etonedemid
// MD5 (RFC 1321), for names other programs made with md5sum. It protects nothing.
#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace entropy {

inline std::string md5(std::string_view text) {
    constexpr std::array<std::array<int, 4>, 4> turns{{{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}}};
    std::string all(text);
    all += '\x80';
    while (all.size() % 64 != 56) all += '\0';
    std::uint64_t bits = std::uint64_t{text.size()} * 8;
    for (unsigned i = 0; i < 8; ++i) all += static_cast<char>(bits >> (8 * i) & 0xffU);

    std::array<std::uint32_t, 4> sum{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U};
    for (std::size_t block = 0; block < all.size(); block += 64) {
        std::array<std::uint32_t, 16> word{};
        for (std::size_t i = 0; i < 64; ++i) word.at(i / 4) |= std::uint32_t{static_cast<unsigned char>(all[block + i])} << (8 * (i % 4));
        auto [a, b, c, d] = sum;
        for (std::size_t i = 0; i < 64; ++i) {
            std::uint32_t mixed = 0;
            std::size_t from = 0;
            switch (i / 16) {
                case 0: mixed = (b & c) | (~b & d); from = i; break;
                case 1: mixed = (d & b) | (~d & c); from = (5 * i + 1) % 16; break;
                case 2: mixed = b ^ c ^ d; from = (3 * i + 5) % 16; break;
                default: mixed = c ^ (b | ~d); from = 7 * i % 16;
            }
            auto step = static_cast<std::uint32_t>(std::floor(std::abs(std::sin(static_cast<double>(i + 1))) * 4294967296.0));
            mixed += a + step + word.at(from);
            a = d, d = c, c = b;
            b += std::rotl(mixed, turns.at(i / 16).at(i % 4));
        }
        sum[0] += a, sum[1] += b, sum[2] += c, sum[3] += d;
    }
    std::string out;
    for (std::uint32_t part : sum)
        for (unsigned i = 0; i < 8; ++i) out += "0123456789abcdef"[part >> (8 * (i / 2) + (i % 2 ? 0 : 4)) & 15U];
    return out;
}

}
