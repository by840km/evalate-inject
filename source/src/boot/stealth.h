#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>

namespace Stealth {

bool WipeHeaders(HANDLE process, uint64_t base, uint32_t wipeBytes, std::wstring* error);

bool UnlinkFromPeb(HANDLE process, uint64_t moduleBase, std::wstring* error);

bool FlushICache(HANDLE process, uint64_t base, uint32_t size);

}
