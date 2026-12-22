#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>

namespace ManualMap {

constexpr uint32_t kInfoMagic = 0x50414D4D;
constexpr uint32_t kInfoVersion = 1;
constexpr uint32_t kStateMagic = 0x49554D43;
constexpr uint32_t kStateVersion = 1;
constexpr uint32_t kTlsOutOfIndexes = 0xFFFFFFFFu;
constexpr size_t kTebTlsSlotsOffset = 0x1480;
constexpr size_t kTebTlsExpansionOffset = 0x1780;

constexpr uint32_t kTlsLowLimit = 64;

constexpr uint32_t kTlsSlotsBias = (uint32_t)(kTebTlsSlotsOffset / sizeof(void*));
constexpr uint32_t kTebSelfOffset = 0x30;

enum class State : LONG {
 Unmapped = 0,
 Mapping = 1,
 Mapped = 2,
 Unmapping = 3,
 Error = 4,
};

struct ImageState {
 uint32_t magic;
 uint32_t version;
 volatile LONG state;
 uint32_t pid;
 uint64_t base;
 uint64_t size;
 uint64_t buildHash;
};

struct MapInfo {
 uint32_t magic;
 uint32_t version;
 uint64_t base;
 uint64_t size;
 uint64_t entryPoint;
 uint64_t tlsIndex;
 uint64_t tlsTemplate;
 uint32_t tlsSize;
 uint32_t tlsZero;
 uint32_t tlsAlignment;
 uint32_t exceptionCount;
 uint64_t exceptionTable;
 uint64_t imageState;
};

struct Result {
 uint64_t base = 0;
 uint32_t size = 0;
 uint64_t buildHash = 0;
};

struct Options {

 bool wipeHeaders = true;

 bool unlinkPeb = false;
};

uint64_t Hash(const void* data, size_t size);
std::wstring StateName(DWORD pid);

bool OpenState(DWORD pid, bool create, HANDLE* handle, ImageState** view, std::wstring* error);
void CloseState(HANDLE handle, ImageState* view);
bool Inject(HANDLE process, DWORD pid, const void* dll, size_t dllSize, Result* result, std::wstring* error);
bool InjectEx(HANDLE process, DWORD pid, const void* dll, size_t dllSize, Result* result, std::wstring* error, const Options& options);
bool WaitUnmapped(DWORD pid, uint32_t timeoutMs, std::wstring* error);

bool Attach(const MapInfo* info);
bool EnsureThreadTls();
bool IsManual();
uint64_t ImageBase();
uint32_t ImageSize();
void MarkMapped();
void MarkFailed();
[[noreturn]] void DetachAndUnmap();

}
