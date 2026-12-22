#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <vector>
#include "stealth.h"

namespace Stealth {
namespace {

bool ReadExact(HANDLE process, uint64_t address, void* buffer, size_t size) {
    SIZE_T read = 0;
    return ReadProcessMemory(process, (LPCVOID)(uintptr_t)address, buffer, size, &read) && read == size;
}

bool WriteExact(HANDLE process, uint64_t address, const void* buffer, size_t size) {
    SIZE_T written = 0;
    return WriteProcessMemory(process, (LPVOID)(uintptr_t)address, buffer, size, &written) && written == size;
}

bool UnlinkRemoteListEntry(HANDLE process, uint64_t nodeAddr) {
    LIST_ENTRY node{};
    if (!ReadExact(process, nodeAddr, &node, sizeof(node))) return false;
    uint64_t flink = (uint64_t)(uintptr_t)node.Flink;
    uint64_t blink = (uint64_t)(uintptr_t)node.Blink;

    bool ok = true;
    ok &= WriteExact(process, blink + offsetof(LIST_ENTRY, Flink), &node.Flink, sizeof(node.Flink));
    ok &= WriteExact(process, flink + offsetof(LIST_ENTRY, Blink), &node.Blink, sizeof(node.Blink));
    return ok;
}

void UnlinkList(HANDLE process, uint64_t headAddr, size_t linkOffset, size_t dllBaseOffset, uint64_t moduleBase) {
    constexpr size_t kMaxEntries = 4096;
    LIST_ENTRY head{};
    if (!ReadExact(process, headAddr, &head, sizeof(head))) return;
    uint64_t current = (uint64_t)(uintptr_t)head.Flink;
    for (size_t i = 0; i < kMaxEntries && current && current != headAddr; ++i) {
        uint64_t nodeAddr = current - linkOffset;
        uint64_t dllBase = 0;
        if (!ReadExact(process, nodeAddr + dllBaseOffset, &dllBase, sizeof(dllBase))) return;

        LIST_ENTRY link{};
        if (!ReadExact(process, current, &link, sizeof(link))) return;
        uint64_t next = (uint64_t)(uintptr_t)link.Flink;
        if (dllBase == moduleBase) {
            UnlinkRemoteListEntry(process, current);
        }
        current = next;
    }
}

}

bool WipeHeaders(HANDLE process, uint64_t base, uint32_t wipeBytes, std::wstring* error) {
    if (!process || !base) { if (error) *error = L"WipeHeaders: invalid arguments"; return false; }
    if (!wipeBytes) wipeBytes = 0x1000;

    if (wipeBytes > 0x1000) wipeBytes = 0x1000;
    std::vector<uint8_t> zeros(wipeBytes, 0);
    DWORD old = 0;

    VirtualProtectEx(process, (LPVOID)(uintptr_t)base, wipeBytes, PAGE_READWRITE, &old);
    bool ok = WriteExact(process, base, zeros.data(), zeros.size());
    VirtualProtectEx(process, (LPVOID)(uintptr_t)base, wipeBytes, PAGE_READONLY, &old);
    FlushICache(process, base, wipeBytes);
    if (!ok && error) *error = L"WipeHeaders: WriteProcessMemory failed";
    return ok;
}

bool FlushICache(HANDLE process, uint64_t base, uint32_t size) {
    return FlushInstructionCache(process, (LPCVOID)(uintptr_t)base, size) != FALSE;
}

bool UnlinkFromPeb(HANDLE process, uint64_t moduleBase, std::wstring* error) {
    if (!process || !moduleBase) { if (error) *error = L"UnlinkFromPeb: invalid arguments"; return false; }

    auto NtQIP = (NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG))
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!NtQIP) { if (error) *error = L"UnlinkFromPeb: NtQueryInformationProcess unavailable"; return false; }

    PROCESS_BASIC_INFORMATION pbi{};
    ULONG retLen = 0;
    constexpr ULONG kProcessBasicInformation = 0;
    if (NtQIP(process, kProcessBasicInformation, &pbi, sizeof(pbi), &retLen) != 0 || !pbi.PebBaseAddress) {
        if (error) *error = L"UnlinkFromPeb: cannot read PEB base";
        return false;
    }
    uint64_t peb = (uint64_t)(uintptr_t)pbi.PebBaseAddress;

    constexpr size_t kPebLdrOffset = 0x18;
    constexpr size_t kInLoadOrder = 0x10;
    constexpr size_t kInMemoryOrder = 0x20;
    constexpr size_t kInInitOrder = 0x30;

    uint64_t ldr = 0;
    if (!ReadExact(process, peb + kPebLdrOffset, &ldr, sizeof(ldr)) || !ldr) {
        if (error) *error = L"UnlinkFromPeb: cannot read PEB->Ldr";
        return false;
    }

    constexpr size_t kInLoadOrderLinks = 0x00;
    constexpr size_t kInMemoryOrderLinks = 0x10;
    constexpr size_t kInInitOrderLinks = 0x20;
    constexpr size_t kDllBase = 0x30;

    UnlinkList(process, ldr + kInLoadOrder, kInLoadOrderLinks, kDllBase, moduleBase);
    UnlinkList(process, ldr + kInMemoryOrder, kInMemoryOrderLinks, kDllBase, moduleBase);
    UnlinkList(process, ldr + kInInitOrder, kInInitOrderLinks, kDllBase, moduleBase);
    return true;
}

}
