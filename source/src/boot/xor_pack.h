#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>

namespace XorPack {

inline void Transform(uint8_t* data, size_t size, const uint8_t* key, size_t keyLen, size_t period = 0) {
    if (!data || !size || !key || !keyLen) return;
    size_t p = period ? period : keyLen;
    if (p == 0) p = 1;

    if (p > keyLen) p = keyLen;
    for (size_t i = 0; i < size; ++i) {
        data[i] ^= key[i % p];
    }
}

inline std::vector<uint8_t> Transformed(const void* data, size_t size, const uint8_t* key, size_t keyLen, size_t period = 0) {
    std::vector<uint8_t> out((const uint8_t*)data, (const uint8_t*)data + size);
    if (!out.empty()) Transform(out.data(), out.size(), key, keyLen, period);
    return out;
}

bool RandomKey(uint8_t* out, size_t len);
inline std::vector<uint8_t> RandomKey(size_t len) {
    std::vector<uint8_t> k(len ? len : 1, 0);
    if (!RandomKey(k.data(), k.size())) {

        uint64_t s = (uint64_t)(uintptr_t)k.data() ^ 0x9E3779B97F4A7C15ull;
        for (auto& b : k) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; b = (uint8_t)s; }
    }
    return k;
}

std::string ToHex(const uint8_t* data, size_t len);
std::vector<uint8_t> FromHex(const std::string& hex);

std::string RandomToken(size_t bytes = 16);

}
