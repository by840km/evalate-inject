#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winternl.h>
#include <cstring>
#include <vector>
#include "manual_map.h"

namespace ManualMap {
namespace {

struct TlsNode {
 SLIST_ENTRY entry;
 DWORD threadId;
 DWORD reserved;
};

MapInfo g_info{};
bool g_manual = false;
bool g_exceptionRegistered = false;
uint64_t g_base = 0;
uint32_t g_size = 0;
uint64_t g_entry = 0;
uint32_t g_tlsDataOffset = 0;
SLIST_HEADER g_tlsList{};
ImageState* g_state = nullptr;
HANDLE g_stateHandle = nullptr;
void* g_unmapStub = nullptr;

using AddTableFn = BOOLEAN(NTAPI*)(PRUNTIME_FUNCTION, DWORD, ULONG64);
using DeleteTableFn = BOOLEAN(NTAPI*)(PRUNTIME_FUNCTION);
using QueryThreadFn = NTSTATUS(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

struct ThreadBasicInformation { NTSTATUS ExitStatus; PVOID TebBaseAddress; CLIENT_ID ClientId; ULONG_PTR AffinityMask; LONG Priority; LONG BasePriority; };

AddTableFn g_addTable = nullptr;
DeleteTableFn g_deleteTable = nullptr;

template <typename T>
T NtdllProc(const char* name) {
 HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
 return ntdll ? (T)GetProcAddress(ntdll, name) : nullptr;
}

struct CodeBuilder {
 std::vector<uint8_t> bytes;
 void U8(uint8_t value) { bytes.push_back(value); }
 void U32(uint32_t value) { for (int i = 0; i < 4; ++i) bytes.push_back((uint8_t)(value >> (i * 8))); }
 void U64(uint64_t value) { for (int i = 0; i < 8; ++i) bytes.push_back((uint8_t)(value >> (i * 8))); }
 void MovRax(uint64_t value) { U8(0x48); U8(0xB8); U64(value); }
 void MovRcx(uint64_t value) { U8(0x48); U8(0xB9); U64(value); }
 void CallRax() { U8(0xFF); U8(0xD0); }
 void SubRsp(uint8_t value) { U8(0x48); U8(0x83); U8(0xEC); U8(value); }
 void AddRsp(uint8_t value) { U8(0x48); U8(0x83); U8(0xC4); U8(value); }
};

void* BuildUnmapStub() {
 HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
 uint64_t freeAddress = (uint64_t)(uintptr_t)GetProcAddress(kernel, "VirtualFree");
 uint64_t exitAddress = (uint64_t)(uintptr_t)GetProcAddress(kernel, "ExitThread");
 uint64_t unmapAddress = (uint64_t)(uintptr_t)GetProcAddress(kernel, "UnmapViewOfFile");
 uint64_t closeAddress = (uint64_t)(uintptr_t)GetProcAddress(kernel, "CloseHandle");
 if (!freeAddress || !exitAddress) return nullptr;
 CodeBuilder code;
 code.MovRcx(g_base);
 code.U8(0x33); code.U8(0xD2);
 code.U8(0x41); code.U8(0xB8); code.U32(MEM_RELEASE);
 code.MovRax(freeAddress);
 code.SubRsp(0x28); code.CallRax(); code.AddRsp(0x28);
 code.U8(0x85); code.U8(0xC0);
 code.U8(0x74);
 size_t jumpToFailure = code.bytes.size();
 code.U8(0);
 if (g_state) {
  code.MovRcx((uint64_t)(uintptr_t)g_state);
  code.U8(0xC7); code.U8(0x41); code.U8(0x08); code.U32((uint32_t)State::Unmapped);
 }
 code.U8(0xEB);
 size_t jumpToCleanup = code.bytes.size();
 code.U8(0);
 size_t failure = code.bytes.size();
 if (g_state) {
  code.MovRcx((uint64_t)(uintptr_t)g_state);
  code.U8(0xC7); code.U8(0x41); code.U8(0x08); code.U32((uint32_t)State::Error);
 }
 size_t cleanup = code.bytes.size();
 if (g_state && unmapAddress) {
  code.MovRcx((uint64_t)(uintptr_t)g_state);
  code.MovRax(unmapAddress);
  code.SubRsp(0x28); code.CallRax(); code.AddRsp(0x28);
 }
 if (g_stateHandle && closeAddress) {
  code.MovRcx((uint64_t)(uintptr_t)g_stateHandle);
  code.MovRax(closeAddress);
  code.SubRsp(0x28); code.CallRax(); code.AddRsp(0x28);
 }

 code.SubRsp(0x20);
 code.MovRax(exitAddress);
 code.U8(0x50);
 code.U8(0x48); code.U8(0xB9);
 size_t selfPatchOffset = code.bytes.size();
 code.U64(0);
 code.U8(0x33); code.U8(0xD2);
 code.U8(0x41); code.U8(0xB8); code.U32(MEM_RELEASE);
 code.MovRax(freeAddress);
 code.U8(0xFF); code.U8(0xE0);
 code.U8(0xCC);
 code.bytes[jumpToFailure] = (uint8_t)(failure - (jumpToFailure + 1));
 code.bytes[jumpToCleanup] = (uint8_t)(cleanup - (jumpToCleanup + 1));
 void* memory = VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!memory) return nullptr;
 uint64_t selfAddr = (uint64_t)(uintptr_t)memory;
 std::memcpy(code.bytes.data() + selfPatchOffset, &selfAddr, sizeof(selfAddr));
 std::memcpy(memory, code.bytes.data(), code.bytes.size());
 DWORD old = 0;
 if (!VirtualProtect(memory, 0x1000, PAGE_EXECUTE_READ, &old)) { VirtualFree(memory, 0, MEM_RELEASE); return nullptr; }
 FlushInstructionCache(GetCurrentProcess(), memory, 0x1000);
 return memory;
}

void** TlsSlotAddress(uint8_t* teb, DWORD index) {
 if (index < kTlsLowLimit) return (void**)(teb + kTebTlsSlotsOffset + index * sizeof(void*));
 auto** expansion = *(void***)(teb + kTebTlsExpansionOffset);
 if (!expansion) return nullptr;
 return (void**)((uint8_t*)expansion + (index - kTlsLowLimit) * sizeof(void*));
}

bool ClearOtherThreads() {
 DWORD index = (DWORD)g_info.tlsIndex;
 if (index == kTlsOutOfIndexes) return true;
 auto* teb = (uint8_t*)NtCurrentTeb();
 void* own = TlsGetValue(index);
 void** ownSlot = TlsSlotAddress(teb, index);
 if (!ownSlot || *ownSlot != own) return false;
 auto query = NtdllProc<QueryThreadFn>("NtQueryInformationThread");
 if (!query) return false;
 bool allCleared = true;
 DWORD current = GetCurrentThreadId();
 for (;;) {
  auto* node = (TlsNode*)InterlockedPopEntrySList(&g_tlsList);
  if (!node) break;
  if (node->threadId == current) {

   if (!own) HeapFree(GetProcessHeap(), 0, node);
   continue;
  }
  void* block = (uint8_t*)node + g_tlsDataOffset;
  bool cleared = false;
  HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, node->threadId);
  if (thread) {
   ThreadBasicInformation basic{};
   if (query(thread, 0, &basic, sizeof(basic), nullptr) >= 0 && basic.TebBaseAddress) {
    void** slot = TlsSlotAddress((uint8_t*)basic.TebBaseAddress, index);
    if (slot && *slot == block) { *slot = nullptr; cleared = true; }
   }
   CloseHandle(thread);
  } else if (GetLastError() == ERROR_INVALID_PARAMETER) {
   cleared = true;
  }
  if (cleared) HeapFree(GetProcessHeap(), 0, node);
  else allCleared = false;
 }
 return allCleared;
}

void CleanupAttach() {
 if (g_state) { UnmapViewOfFile(g_state); g_state = nullptr; }
 if (g_stateHandle) { CloseHandle(g_stateHandle); g_stateHandle = nullptr; }
 if (g_exceptionRegistered && g_deleteTable) {
  g_deleteTable((PRUNTIME_FUNCTION)(uintptr_t)g_info.exceptionTable);
  g_exceptionRegistered = false;
 }
}

}

bool Attach(const MapInfo* info) {
 if (!info || info->magic != kInfoMagic || info->version != kInfoVersion) return false;
 g_info = *info;
 g_manual = true;
 g_base = info->base;
 g_size = (uint32_t)info->size;
 g_entry = info->entryPoint;
 uint32_t alignment = info->tlsAlignment ? info->tlsAlignment : 16;
 if (alignment > 64) alignment = 64;
 g_tlsDataOffset = (uint32_t)((sizeof(TlsNode) + (size_t)alignment - 1) & ~(size_t)(alignment - 1));
 InitializeSListHead(&g_tlsList);
 if (info->exceptionTable && info->exceptionCount) {
  g_addTable = NtdllProc<AddTableFn>("RtlAddFunctionTable");
  g_deleteTable = NtdllProc<DeleteTableFn>("RtlDeleteFunctionTable");
  if (!g_addTable || !g_deleteTable) return false;
  g_exceptionRegistered = g_addTable((PRUNTIME_FUNCTION)(uintptr_t)info->exceptionTable,
   info->exceptionCount, info->base) != FALSE;
  if (!g_exceptionRegistered) return false;
 }
 wchar_t name[64]{};
 wsprintfW(name, L"Local\\MinecraftUI.Image.%u", GetCurrentProcessId());
 g_stateHandle = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
 if (!g_stateHandle) { CleanupAttach(); return false; }
 g_state = (ImageState*)MapViewOfFile(g_stateHandle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ImageState));
 if (!g_state) { CleanupAttach(); return false; }
 g_state->base = info->base;
 g_state->size = info->size;
 InterlockedExchange(&g_state->state, (LONG)State::Mapping);
 g_unmapStub = BuildUnmapStub();
 if (!g_unmapStub) { CleanupAttach(); return false; }
 return true;
}

bool EnsureThreadTls() {
 if (!g_manual) return true;
 if (g_info.tlsIndex == kTlsOutOfIndexes || !g_info.tlsTemplate || (!g_info.tlsSize && !g_info.tlsZero)) return true;
 DWORD index = (DWORD)g_info.tlsIndex;
 if (TlsGetValue(index)) return true;
 size_t total = (size_t)g_tlsDataOffset + g_info.tlsSize + g_info.tlsZero;
 auto* node = (TlsNode*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, total);
 if (!node) return false;
 node->threadId = GetCurrentThreadId();
 uint8_t* data = (uint8_t*)node + g_tlsDataOffset;
 if (g_info.tlsSize) CopyMemory(data, (const void*)(uintptr_t)g_info.tlsTemplate, g_info.tlsSize);
 if (!TlsSetValue(index, data)) { HeapFree(GetProcessHeap(), 0, node); return false; }
 InterlockedPushEntrySList(&g_tlsList, &node->entry);
 return true;
}

bool IsManual() { return g_manual; }
uint64_t ImageBase() { return g_base; }
uint32_t ImageSize() { return g_size; }

void MarkMapped() {
 if (g_state) InterlockedExchange(&g_state->state, (LONG)State::Mapped);
}

void MarkFailed() {
 if (g_state) InterlockedExchange(&g_state->state, (LONG)State::Error);
}

[[noreturn]] void DetachAndUnmap() {
 void* stub = g_unmapStub;
 bool cleared = ClearOtherThreads();
 if (g_state) InterlockedExchange(&g_state->state, (LONG)State::Unmapping);
 using Entry = BOOL(WINAPI*)(HMODULE, DWORD, LPVOID);
 ((Entry)(uintptr_t)g_entry)((HMODULE)(uintptr_t)g_base, DLL_PROCESS_DETACH, nullptr);

 if (g_exceptionRegistered && g_deleteTable) {
  g_deleteTable((PRUNTIME_FUNCTION)(uintptr_t)g_info.exceptionTable);
  g_exceptionRegistered = false;
 }
 DWORD index = (DWORD)g_info.tlsIndex;
 if (index != kTlsOutOfIndexes) {
  void* own = TlsGetValue(index);
  TlsSetValue(index, nullptr);
  if (own) HeapFree(GetProcessHeap(), 0, (uint8_t*)own - g_tlsDataOffset);
  if (cleared) TlsFree(index);
 }
 if (!stub) {
  if (g_state) InterlockedExchange(&g_state->state, (LONG)State::Error);
  ExitThread(0);
 }
 ((void(*)())stub)();
 ExitThread(0);
}

}
