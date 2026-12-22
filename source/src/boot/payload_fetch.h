#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace PayloadFetch {

struct Request {
    std::wstring url;
    std::wstring token;
    std::wstring extraHeaders;
    uint32_t timeoutMs = 15000;
};

struct Response {
    std::vector<uint8_t> body;
    std::vector<uint8_t> xorKey;
    size_t xorPeriod = 0;
    unsigned status = 0;
    std::wstring usedToken;
};

bool Fetch(const Request& req, Response* out, std::wstring* error);

bool FetchPayload(const Request& req, std::vector<uint8_t>* payload, std::wstring* error, Response* rawOut = nullptr);

std::wstring FreshToken(size_t bytes = 16);

}
