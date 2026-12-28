// Author: etonedemid
#include "hash.hpp"
#include <array>
#include <bit>

namespace usage {
namespace {

using Word = std::uint32_t;
std::uint64_t byte(std::string_view s, std::size_t i) { return static_cast<unsigned char>(s[i]); }

// The text, a one, zeros and the length: whole blocks of 64 bytes.
std::string filled(std::string_view text) {
    std::string all(text);
    all += '\x80';
    while (all.size() % 64 != 56) all += '\0';
    const std::uint64_t bits = std::uint64_t{text.size()} * 8;
    for (unsigned shift = 64; shift > 0; shift -= 8) all += static_cast<char>(bits >> (shift - 8) & 0xffU);
    return all;
}
Word big(std::string_view s, std::size_t at) { return static_cast<Word>(byte(s, at) << 24 | byte(s, at + 1) << 16 | byte(s, at + 2) << 8 | byte(s, at + 3)); }
template <class T> void hex(std::string &out, T value) {
    for (unsigned shift = sizeof(T) * 8; shift > 0; shift -= 4) out += "0123456789abcdef"[value >> (shift - 4) & 15U];
}

constexpr std::array<Word, 64> constants{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

__extension__ using Wide = unsigned __int128;
std::uint64_t mixed(std::uint64_t a, std::uint64_t b) {
    const Wide all = Wide{a} * b;
    return static_cast<std::uint64_t>(all) ^ static_cast<std::uint64_t>(all >> 64);
}

}

std::string sha1(std::string_view text) {
    const std::string all = filled(text);
    std::array<Word, 5> sum{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U, 0xc3d2e1f0U};
    for (std::size_t block = 0; block < all.size(); block += 64) {
        std::array<Word, 80> w{};
        for (std::size_t i = 0; i < 16; ++i) w.at(i) = big(all, block + i * 4);
        for (std::size_t i = 16; i < 80; ++i) w.at(i) = std::rotl(w.at(i - 3) ^ w.at(i - 8) ^ w.at(i - 14) ^ w.at(i - 16), 1);
        auto [a, b, c, d, e] = sum;
        for (std::size_t i = 0; i < 80; ++i) {
            const Word mixed = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999U : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1U : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdcU : (b ^ c ^ d) + 0xca62c1d6U;
            const Word next = std::rotl(a, 5) + mixed + e + w.at(i);
            e = d, d = c, c = std::rotl(b, 30), b = a, a = next;
        }
        sum[0] += a, sum[1] += b, sum[2] += c, sum[3] += d, sum[4] += e;
    }
    std::string out;
    for (Word part : sum) hex(out, part);
    return out;
}

std::string sha256(std::string_view text) {
    const std::string all = filled(text);
    std::array<Word, 8> sum{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU, 0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    for (std::size_t block = 0; block < all.size(); block += 64) {
        std::array<Word, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) w.at(i) = big(all, block + i * 4);
        for (std::size_t i = 16; i < 64; ++i) {
            const Word x = w.at(i - 15), y = w.at(i - 2);
            w.at(i) = w.at(i - 16) + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ x >> 3) + w.at(i - 7) + (std::rotr(y, 17) ^ std::rotr(y, 19) ^ y >> 10);
        }
        auto [a, b, c, d, e, f, g, h] = sum;
        for (std::size_t i = 0; i < 64; ++i) {
            const Word one = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) + constants.at(i) + w.at(i);
            const Word two = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g, g = f, f = e, e = d + one, d = c, c = b, b = a, a = one + two;
        }
        sum[0] += a, sum[1] += b, sum[2] += c, sum[3] += d, sum[4] += e, sum[5] += f, sum[6] += g, sum[7] += h;
    }
    std::string out;
    for (Word part : sum) hex(out, part);
    return out;
}
std::uint64_t quick(std::string_view s, std::uint64_t seed) {
    constexpr std::uint64_t one = 0xa0761d6478bd642fU, two = 0xe7037ed1a0b428dbU;
    std::uint64_t sum = mixed(seed ^ one, s.size() ^ two);
    std::size_t i = 0;
    for (; i + 8 <= s.size(); i += 8) {
        std::uint64_t word = 0;
        for (std::size_t k = 0; k < 8; ++k) word |= byte(s, i + k) << (8 * k);
        sum = mixed(sum ^ word, one);
    }
    std::uint64_t rest = 0;
    for (std::size_t k = 0; i + k < s.size(); ++k) rest |= byte(s, i + k) << (8 * k);
    return mixed(sum ^ rest ^ two, mixed(sum, one) ^ two);
}

}
