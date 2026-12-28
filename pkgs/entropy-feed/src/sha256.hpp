// Author: etonedemid
// SHA-256 (FIPS 180-4), fed piece by piece: the name of a picture in the history. Where the processor has instructions for it, they do
// the work, ten times as fast.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <immintrin.h>
#include <span>
#include <string>
#include <string_view>

namespace feed {

class Sha256 {
    static constexpr std::array<std::uint32_t, 64> k{
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
        0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
        0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
        0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::string left;       // of the last block
    std::uint64_t size = 0;
    bool hardware = by_hardware();

    static __m128i sixteen(std::string_view from) {
        std::array<char, 16> bytes{};
        from.copy(bytes.data(), bytes.size());
        return std::bit_cast<__m128i>(bytes);
    }
    // The state goes in and out as ABEF and CDGH, the way these instructions want it.
    __attribute__((target("sha,sse4.1"))) void blocks_by_hardware(std::string_view b) {
        const __m128i turn = _mm_set_epi64x(0x0c0d0e0f08090a0b, 0x0405060700010203);
        const auto word = [](std::uint32_t v) { return static_cast<int>(v); };
        __m128i abef = _mm_set_epi32(word(h[0]), word(h[1]), word(h[4]), word(h[5])), cdgh = _mm_set_epi32(word(h[2]), word(h[3]), word(h[6]), word(h[7]));
        for (; b.size() >= 64; b.remove_prefix(64)) {
            const __m128i first = abef, second = cdgh;
            struct Four { __m128i words; };
            std::array<Four, 4> w{};
            for (std::size_t i = 0; i < 4; ++i) w.at(i).words = _mm_shuffle_epi8(sixteen(b.substr(i * 16, 16)), turn);
            for (std::size_t i = 0; i < 16; ++i) {
                if (i >= 4) {       // W[i] of the four before it
                    const __m128i a = w.at(i % 4).words, c = w.at((i + 1) % 4).words, e = w.at((i + 2) % 4).words, g = w.at((i + 3) % 4).words;
                    w.at(i % 4).words = _mm_sha256msg2_epu32(_mm_add_epi32(_mm_sha256msg1_epu32(a, c), _mm_alignr_epi8(g, e, 4)), g);
                }
                const __m128i sum = _mm_add_epi32(w.at(i % 4).words, _mm_set_epi32(word(k[i * 4 + 3]), word(k[i * 4 + 2]), word(k[i * 4 + 1]), word(k[i * 4])));
                cdgh = _mm_sha256rnds2_epu32(cdgh, abef, sum);
                abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(sum, 0x0e));
            }
            abef = _mm_add_epi32(abef, first), cdgh = _mm_add_epi32(cdgh, second);
        }
        const auto one = std::bit_cast<std::array<std::uint32_t, 4>>(abef), two = std::bit_cast<std::array<std::uint32_t, 4>>(cdgh);
        h = {one[3], one[2], two[3], two[2], one[1], one[0], two[1], two[0]};
    }
    static bool by_hardware() {
        static const bool has = __builtin_cpu_supports("sha") && __builtin_cpu_supports("sse4.1");
        return has;
    }

    void blocks(std::string_view b) {
        if (hardware) return blocks_by_hardware(b);
        for (; b.size() >= 64; b.remove_prefix(64)) block(b.substr(0, 64));
    }
    void block(std::string_view b) {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 64; ++i) w[i / 4] = w[i / 4] << 8U | static_cast<unsigned char>(b[i]);
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t a = w[i - 15], c = w[i - 2];
            w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ a >> 3U) + w[i - 7] + (std::rotr(c, 17) ^ std::rotr(c, 19) ^ c >> 10U);
        }
        auto v = h;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t one = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const std::uint32_t two = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {one + two, v[0], v[1], v[2], v[3] + one, v[4], v[5], v[6]};
        }
        for (std::size_t i = 0; i < 8; ++i) h[i] += v[i];
    }
public:
    void add(std::string_view bytes) {
        size += bytes.size();
        if (!left.empty()) {
            const auto more = bytes.substr(0, 64 - left.size());
            left += more;
            bytes.remove_prefix(more.size());
            if (left.size() < 64) return;
            blocks(left);
            left.clear();
        }
        blocks(bytes);
        left = bytes.substr(bytes.size() - bytes.size() % 64);
    }
    // Without them, for a comparison.
    void by_hand() { hardware = false; }
    // Once, at the end.
    std::string hex() {
        const std::uint64_t bits = size * 8;
        std::string end(1, '\x80');
        end.append((119 - size % 64) % 64, '\0');
        for (unsigned shift = 64; shift; ) end += static_cast<char>(static_cast<unsigned char>(bits >> (shift -= 8) & 0xffU));
        add(end);
        std::string out;
        for (std::uint32_t word : h) for (unsigned shift = 32; shift; ) out += "0123456789abcdef"[word >> (shift -= 4) & 15U];
        return out;
    }
};

}
