// Author: etonedemid
// Sums of bytes. SHA-1 and SHA-256 (FIPS 180-4) name the files the Python collectors made; the quick one of 64
// bits stands for keys that are only ever compared. None of them protects anything.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace usage {

std::string sha1(std::string_view bytes);       // in hex digits
std::string sha256(std::string_view bytes);
std::uint64_t quick(std::string_view bytes, std::uint64_t seed = 0);

}
