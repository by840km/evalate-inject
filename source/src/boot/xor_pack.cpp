#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "xor_pack.h"

extern "C" BOOLEAN NTAPI SystemFunction036(PVOID RandomBuffer, ULONG RandomBufferLength);

namespace XorPack {

bool RandomKey(uint8_t* out, size_t len) {
    if (!out || !len) return false;

    return SystemFunction036(out, (ULONG)len) != FALSE;
}

std::string ToHex(const uint8_t* data, size_t len) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 0x0F]);
    }
    return out;
}

std::vector<uint8_t> FromHex(const std::string& hex) {
    std::vector<uint8_t> out;
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    size_t n = hex.size();
    out.reserve(n / 2);
    for (size_t i = 0; i + 1 < n; i += 2) {
        int hi = val(hex[i]);
        int lo = val(hex[i + 1]);
        if (hi < 0 || lo < 0) break;
        out.push_back((uint8_t)((hi << 4) | lo));
    }
    return out;
}

std::string RandomToken(size_t bytes) {
    std::vector<uint8_t> buf = RandomKey(bytes ? bytes : 1);
    return ToHex(buf.data(), buf.size());
}

}
