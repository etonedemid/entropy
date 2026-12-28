// Author: etonedemid
// SHA-256 (FIPS 180-4), for telling which version of a packaged file is in place. Not for secrets.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace command {

class Sha256 {
    static constexpr std::array<std::uint32_t, 64> keys{
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<std::uint32_t, 8> state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<std::uint32_t, 16> block{};
    std::uint64_t size = 0;             // bytes so far

    constexpr void put(unsigned char byte) {
        std::uint32_t &word = block.at(size / 4 % 16);
        word = word << 8U | byte;
        if (++size % 64 == 0) mix();
    }
    constexpr void mix() {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 64; ++i) {
            if (i < 16) { w.at(i) = block.at(i); continue; }
            const std::uint32_t a = w.at(i - 15), b = w.at(i - 2);
            w.at(i) = w.at(i - 16) + w.at(i - 7) + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ a >> 3U) + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ b >> 10U);
        }
        auto [a, b, c, d, e, f, g, h] = state;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t one = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + keys.at(i) + w.at(i);
            const std::uint32_t two = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g, g = f, f = e, e = d + one, d = c, c = b, b = a, a = one + two;
        }
        const std::array<std::uint32_t, 8> more{a, b, c, d, e, f, g, h};
        for (std::size_t i = 0; i < 8; ++i) state.at(i) += more.at(i);
    }
public:
    constexpr void add(std::string_view text) { for (char c : text) put(static_cast<unsigned char>(c)); }
    // 64 hex digits. Nothing can be added after this.
    constexpr std::string hex() {
        const std::uint64_t bits = size * 8;
        put(0x80);
        while (size % 64 != 56) put(0);
        for (unsigned i = 0; i < 8; ++i) put(static_cast<unsigned char>(bits >> (56 - 8 * i) & 0xffU));
        std::string out;
        for (std::uint32_t word : state) for (unsigned i = 0; i < 8; ++i) out += std::string_view("0123456789abcdef").at(word >> (28 - 4 * i) & 15U);
        return out;
    }
};
static_assert([] { Sha256 s; s.add("abc"); return s.hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"; }());
static_assert([] { Sha256 s; s.add("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"); return s.hex() == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"; }());

}
