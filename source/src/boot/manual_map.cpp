#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "manual_map.h"
#include "stealth.h"

namespace ManualMap {
namespace {

constexpr uint32_t kPageSize = 0x1000;

std::wstring Win32Error(const wchar_t* what) {
 return std::wstring(what) + L" (error " + std::to_wstring(GetLastError()) + L")";
}

std::wstring Widen(const char* text) {
 if (!text) return L"";
 int count = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
 if (count <= 1) return L"";
 std::wstring result(count - 1, L'\0');
 MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), count);
 return result;
}

std::string Lower(std::string text) {
 for (char& c : text) c = (char)std::tolower((unsigned char)c);
 return text;
}

bool ReadExact(HANDLE process, uint64_t address, void* buffer, size_t size) {
 SIZE_T read = 0;
 return ReadProcessMemory(process, (LPCVOID)(uintptr_t)address, buffer, size, &read) && read == size;
}

bool WriteExact(HANDLE process, uint64_t address, const void* buffer, size_t size) {
 SIZE_T written = 0;
 return WriteProcessMemory(process, (LPVOID)(uintptr_t)address, buffer, size, &written) && written == size;
}

uint64_t AlignUp(uint64_t value, uint64_t alignment) {
 return (value + alignment - 1) & ~(alignment - 1);
}

uint64_t RemoteModuleBase(DWORD pid, const char* name) {
 int length = MultiByteToWideChar(CP_UTF8, 0, name, -1, nullptr, 0);
 if (length <= 1) return 0;
 std::wstring wanted((size_t)length, L'\0');
 MultiByteToWideChar(CP_UTF8, 0, name, -1, wanted.data(), length);
 wanted.resize((size_t)length - 1);
 HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
 if (snapshot == INVALID_HANDLE_VALUE) return 0;
 MODULEENTRY32W entry{};
 entry.dwSize = sizeof(entry);
 uint64_t result = 0;
 if (Module32FirstW(snapshot, &entry)) {
  do {
   if (!_wcsicmp(entry.szModule, wanted.c_str())) { result = (uint64_t)(uintptr_t)entry.modBaseAddr; break; }
  } while (Module32NextW(snapshot, &entry));
 }
 CloseHandle(snapshot);
 return result;
}

bool LoadInTarget(HANDLE process, const char* name, std::wstring* error) {
 size_t length = std::strlen(name) + 1;
 void* remote = VirtualAllocEx(process, nullptr, length, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!remote) { *error = Win32Error(L"VirtualAllocEx(module name)"); return false; }
 bool ok = WriteExact(process, (uint64_t)(uintptr_t)remote, name, length);
 if (ok) {
  HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
  auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(kernel, "LoadLibraryA");
  HANDLE thread = load ? CreateRemoteThread(process, nullptr, 0, load, remote, 0, nullptr) : nullptr;
  if (!thread) { *error = Win32Error(L"CreateRemoteThread(LoadLibraryA)"); ok = false; }
  else {
   ok = WaitForSingleObject(thread, 15000) == WAIT_OBJECT_0;
   CloseHandle(thread);
   if (!ok) *error = L"LoadLibraryA timed out in the target process";
  }
 }
 VirtualFreeEx(process, remote, 0, MEM_RELEASE);
 return ok;
}

std::string HostModuleName(const std::string& file) {
 HMODULE local = LoadLibraryA(file.c_str());
 if (!local) return file;
 char path[MAX_PATH]{};
 DWORD length = GetModuleFileNameA(local, path, MAX_PATH);
 FreeLibrary(local);
 if (!length || length >= MAX_PATH) return file;
 const char* leaf = std::strrchr(path, '\\');
 return Lower(leaf ? leaf + 1 : path);
}

uint64_t EnsureRemoteModule(HANDLE process, DWORD pid, const char* name, std::wstring* error) {
 uint64_t base = RemoteModuleBase(pid, name);
 if (base) return base;
 std::string file = name;
 if (file.find('.') == std::string::npos) file += ".dll";
 std::string host = HostModuleName(file);
 if (host != file) {
  base = RemoteModuleBase(pid, host.c_str());
  if (base) return base;
 }
 if (!LoadInTarget(process, file.c_str(), error)) return 0;
 for (int i = 0; i < 300; ++i) {
  base = RemoteModuleBase(pid, file.c_str());
  if (base) return base;
  if (host != file) {
   base = RemoteModuleBase(pid, host.c_str());
   if (base) return base;
  }
  Sleep(10);
 }
 *error = L"Module did not appear after loading: " + Widen(file.c_str());
 return 0;
}

struct RemoteExports;
using ModuleCache = std::unordered_map<uint64_t, std::unique_ptr<RemoteExports>>;
RemoteExports* GetExports(HANDLE process, uint64_t base, ModuleCache& cache, std::wstring* error);

struct RemoteExports {
 uint64_t base = 0;
 uint32_t exportRva = 0;
 uint32_t exportSize = 0;
 uint32_t ordinalBase = 0;
 std::vector<uint32_t> functions;
 std::unordered_map<std::string, uint32_t> names;

 bool Parse(HANDLE process, uint64_t moduleBase, std::wstring* error);
 bool ResolveRva(HANDLE process, DWORD pid, uint32_t rva, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth);
 bool ResolveName(HANDLE process, DWORD pid, const char* name, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth);
 bool ResolveOrdinal(HANDLE process, DWORD pid, uint16_t ordinal, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth);
};

bool RemoteExports::Parse(HANDLE process, uint64_t moduleBase, std::wstring* error) {
 base = moduleBase;
 IMAGE_DOS_HEADER dos{};
 if (!ReadExact(process, moduleBase, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE) {
  *error = L"Cannot read the target module DOS header"; return false;
 }
 if (dos.e_lfanew < 0 || dos.e_lfanew > 0x10000) { *error = L"Invalid target module e_lfanew"; return false; }
 IMAGE_NT_HEADERS64 nt{};
 if (!ReadExact(process, moduleBase + (uint32_t)dos.e_lfanew, &nt, sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE) {
  *error = L"Cannot read the target module NT header"; return false;
 }
 if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) { *error = L"Target module is not x64"; return false; }
 const IMAGE_DATA_DIRECTORY& dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
 if (!dir.VirtualAddress || dir.Size < sizeof(IMAGE_EXPORT_DIRECTORY)) {
  *error = L"Target module has no export directory"; return false;
 }
 IMAGE_EXPORT_DIRECTORY ed{};
 if (!ReadExact(process, moduleBase + dir.VirtualAddress, &ed, sizeof(ed))) {
  *error = L"Cannot read the target export directory"; return false;
 }
 if (ed.NumberOfFunctions > 0x100000 || ed.NumberOfNames > 0x100000) {
  *error = L"Unreasonable export table size"; return false;
 }
 exportRva = dir.VirtualAddress;
 exportSize = dir.Size;
 ordinalBase = ed.Base;
 functions.resize(ed.NumberOfFunctions);
 if (ed.NumberOfFunctions && !ReadExact(process, moduleBase + ed.AddressOfFunctions, functions.data(), functions.size() * sizeof(uint32_t))) {
  *error = L"Cannot read the target export address table"; return false;
 }
 std::vector<uint32_t> nameRvas(ed.NumberOfNames);
 std::vector<uint16_t> nameOrdinals(ed.NumberOfNames);
 if (ed.NumberOfNames) {
  if (!ReadExact(process, moduleBase + ed.AddressOfNames, nameRvas.data(), nameRvas.size() * sizeof(uint32_t)) ||
      !ReadExact(process, moduleBase + ed.AddressOfNameOrdinals, nameOrdinals.data(), nameOrdinals.size() * sizeof(uint16_t))) {
   *error = L"Cannot read the target export name tables"; return false;
  }
 }
 for (size_t i = 0; i < nameRvas.size(); ++i) {
  char text[512]{};
  SIZE_T read = 0;
  if (!ReadProcessMemory(process, (LPCVOID)(uintptr_t)(moduleBase + nameRvas[i]), text, sizeof(text) - 1, &read)) continue;
  text[sizeof(text) - 1] = 0;
  uint16_t index = nameOrdinals[i];
  if (index < functions.size()) names.emplace(Lower(text), functions[index]);
 }
 return true;
}

RemoteExports* GetExports(HANDLE process, uint64_t base, ModuleCache& cache, std::wstring* error) {
 auto found = cache.find(base);
 if (found != cache.end()) return found->second.get();
 auto exports = std::make_unique<RemoteExports>();
 if (!exports->Parse(process, base, error)) return nullptr;
 RemoteExports* raw = exports.get();
 cache.emplace(base, std::move(exports));
 return raw;
}

bool RemoteExports::ResolveRva(HANDLE process, DWORD pid, uint32_t rva, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth) {
 if (depth > 8) { *error = L"Import forwarder chain is too deep"; return false; }
 if (!rva) { *error = L"Import resolved to a null RVA"; return false; }
 if (rva >= exportRva && rva < exportRva + exportSize) {
  char forwarder[512]{};
  SIZE_T read = 0;
  if (!ReadProcessMemory(process, (LPCVOID)(uintptr_t)(base + rva), forwarder, sizeof(forwarder) - 1, &read)) {
   *error = L"Cannot read an import forwarder string"; return false;
  }
  forwarder[sizeof(forwarder) - 1] = 0;
  char* dot = std::strchr(forwarder, '.');
  if (!dot) { *error = L"Malformed import forwarder: " + Widen(forwarder); return false; }
  *dot = 0;
  const char* module = forwarder;
  const char* function = dot + 1;
  std::string moduleName = module;
  if (moduleName.find('.') == std::string::npos) moduleName += ".dll";
  uint64_t forwardBase = EnsureRemoteModule(process, pid, moduleName.c_str(), error);
  if (!forwardBase) return false;
  RemoteExports* exports = GetExports(process, forwardBase, cache, error);
  if (!exports) return false;
  if (function[0] == '#') {
   char* end = nullptr;
   unsigned long ordinal = std::strtoul(function + 1, &end, 10);
   if (ordinal > 0xFFFF) { *error = L"Invalid forwarded ordinal"; return false; }
   return exports->ResolveOrdinal(process, pid, (uint16_t)ordinal, cache, address, error, depth + 1);
  }
  return exports->ResolveName(process, pid, function, cache, address, error, depth + 1);
 }
 *address = base + rva;
 return true;
}

bool RemoteExports::ResolveName(HANDLE process, DWORD pid, const char* name, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth) {
 auto found = names.find(Lower(name));
 if (found == names.end()) { *error = L"Export not found: " + Widen(name); return false; }
 return ResolveRva(process, pid, found->second, cache, address, error, depth);
}

bool RemoteExports::ResolveOrdinal(HANDLE process, DWORD pid, uint16_t ordinal, ModuleCache& cache, uint64_t* address, std::wstring* error, int depth) {
 if (ordinal < ordinalBase) { *error = L"Ordinal below the export base"; return false; }
 uint32_t index = (uint32_t)ordinal - ordinalBase;
 if (index >= functions.size()) { *error = L"Ordinal outside the export table"; return false; }
 return ResolveRva(process, pid, functions[index], cache, address, error, depth);
}

struct Parsed {
 const uint8_t* data = nullptr;
 size_t size = 0;
 const IMAGE_DOS_HEADER* dos = nullptr;
 const IMAGE_NT_HEADERS64* nt = nullptr;
 const IMAGE_SECTION_HEADER* sections = nullptr;
};

bool ParseImage(const void* data, size_t size, Parsed* parsed, std::wstring* error) {
 if (!data || size < sizeof(IMAGE_DOS_HEADER)) { *error = L"Embedded image is too small"; return false; }
 const auto* dos = (const IMAGE_DOS_HEADER*)data;
 if (dos->e_magic != IMAGE_DOS_SIGNATURE) { *error = L"Embedded image has no MZ header"; return false; }
 if (dos->e_lfanew < 0 || (size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS64) > size) { *error = L"Embedded image NT header is out of range"; return false; }
 const auto* nt = (const IMAGE_NT_HEADERS64*)((const uint8_t*)data + dos->e_lfanew);
 if (nt->Signature != IMAGE_NT_SIGNATURE) { *error = L"Embedded image has no PE signature"; return false; }
 if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
  *error = L"Embedded image is not x64"; return false;
 }
 if (!nt->FileHeader.NumberOfSections) { *error = L"Embedded image has no sections"; return false; }
 const auto* sections = IMAGE_FIRST_SECTION(nt);
 if ((const uint8_t*)(sections + nt->FileHeader.NumberOfSections) > (const uint8_t*)data + size) {
  *error = L"Embedded image section table is out of range"; return false;
 }
 if (nt->OptionalHeader.SizeOfImage < nt->OptionalHeader.SizeOfHeaders ||
     nt->OptionalHeader.SizeOfHeaders > size ||
     nt->OptionalHeader.SizeOfImage > 0x40000000) {
  *error = L"Embedded image sizes are invalid"; return false;
 }
 parsed->data = (const uint8_t*)data;
 parsed->size = size;
 parsed->dos = dos;
 parsed->nt = nt;
 parsed->sections = sections;
 return true;
}

bool BuildImage(const Parsed& parsed, std::vector<uint8_t>* image, std::wstring* error) {
 image->assign(parsed.nt->OptionalHeader.SizeOfImage, 0);
 std::memcpy(image->data(), parsed.data, parsed.nt->OptionalHeader.SizeOfHeaders);
 for (WORD i = 0; i < parsed.nt->FileHeader.NumberOfSections; ++i) {
  const IMAGE_SECTION_HEADER& section = parsed.sections[i];
  if (!section.SizeOfRawData) continue;
  if ((uint64_t)section.PointerToRawData + section.SizeOfRawData > parsed.size ||
      (uint64_t)section.VirtualAddress + section.SizeOfRawData > image->size()) {
   *error = L"Embedded image section is out of range"; return false;
  }
  std::memcpy(image->data() + section.VirtualAddress, parsed.data + section.PointerToRawData, section.SizeOfRawData);
 }
 return true;
}

int PatchTlsAccess(const Parsed& parsed, std::vector<uint8_t>& image, uint32_t tebDisplacement, std::wstring* error) {
 int patched = 0;
 for (WORD i = 0; i < parsed.nt->FileHeader.NumberOfSections; ++i) {
  const IMAGE_SECTION_HEADER& section = parsed.sections[i];
  if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
  uint64_t span = std::max<uint64_t>(section.Misc.VirtualSize, section.SizeOfRawData);
  if (!span) continue;
  if ((uint64_t)section.VirtualAddress + span > image.size()) { *error = L"Executable section is out of range"; return -1; }
  uint8_t* start = image.data() + section.VirtualAddress;
  for (size_t offset = 0; offset + 9 <= span; ++offset) {
   uint8_t* code = start + offset;

   if (code[0] != 0x65 || (code[1] & 0xF8) != 0x48 || code[2] != 0x8B || (code[3] & 0xC7) != 0x04 ||
       code[4] != 0x25 || *(const uint32_t*)(code + 5) != 0x58) {
    continue;
   }
   *(uint32_t*)(code + 5) = tebDisplacement;
   ++patched;
   offset += 8;
  }
 }
 return patched;
}

bool ApplyRelocations(std::vector<uint8_t>& image, uint64_t preferred, uint64_t actual, std::wstring* error) {
 if (preferred == actual) return true;
 const auto* dos = (const IMAGE_DOS_HEADER*)image.data();
 const auto* nt = (const IMAGE_NT_HEADERS64*)(image.data() + dos->e_lfanew);
 const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
 if (!dir.VirtualAddress || !dir.Size) { *error = L"Image has no relocation table and cannot move"; return false; }
 uint64_t delta = actual - preferred;
 size_t offset = 0;
 while (offset < dir.Size) {
  if (dir.VirtualAddress + offset + sizeof(IMAGE_BASE_RELOCATION) > image.size()) { *error = L"Relocation block is out of range"; return false; }
  const auto* block = (const IMAGE_BASE_RELOCATION*)(image.data() + dir.VirtualAddress + offset);
  if (block->SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION) || offset + block->SizeOfBlock > dir.Size) {
   *error = L"Malformed relocation block"; return false;
  }
  size_t count = (block->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(WORD);
  const auto* entries = (const WORD*)(block + 1);
  for (size_t i = 0; i < count; ++i) {
   uint32_t type = entries[i] >> 12;
   uint32_t rva = block->VirtualAddress + (entries[i] & 0x0FFF);
   if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
   if (type == IMAGE_REL_BASED_DIR64) {
    if ((uint64_t)rva + sizeof(uint64_t) > image.size()) { *error = L"Relocation target is out of range"; return false; }
    *(uint64_t*)(image.data() + rva) += delta;
   } else if (type == IMAGE_REL_BASED_HIGHLOW) {
    if ((uint64_t)rva + sizeof(uint32_t) > image.size()) { *error = L"Relocation target is out of range"; return false; }
    *(uint32_t*)(image.data() + rva) += (uint32_t)delta;
   } else {
    *error = L"Unsupported relocation type " + std::to_wstring(type); return false;
   }
  }
  offset += block->SizeOfBlock;
 }
 return true;
}

bool ResolveImports(HANDLE process, DWORD pid, const Parsed& parsed, std::vector<uint8_t>& image, std::wstring* error) {
 const IMAGE_DATA_DIRECTORY& dir = parsed.nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
 if (!dir.VirtualAddress) return true;
 if ((uint64_t)dir.VirtualAddress + dir.Size > image.size()) { *error = L"Import directory is out of range"; return false; }
 ModuleCache cache;
 auto* descriptor = (IMAGE_IMPORT_DESCRIPTOR*)(image.data() + dir.VirtualAddress);
 for (; descriptor->Name; ++descriptor) {
  if (descriptor->Name >= image.size() || descriptor->FirstThunk >= image.size()) {
   *error = L"Import descriptor is out of range"; return false;
  }
  const char* moduleName = (const char*)(image.data() + descriptor->Name);
  uint64_t moduleBase = EnsureRemoteModule(process, pid, moduleName, error);
  if (!moduleBase) return false;
  RemoteExports* exports = GetExports(process, moduleBase, cache, error);
  if (!exports) return false;
  auto* iat = (uint64_t*)(image.data() + descriptor->FirstThunk);
  auto* ilt = descriptor->OriginalFirstThunk ? (uint64_t*)(image.data() + descriptor->OriginalFirstThunk) : iat;
  for (; *ilt; ++ilt, ++iat) {
   if ((uint8_t*)(iat + 1) > image.data() + image.size() || (uint8_t*)(ilt + 1) > image.data() + image.size()) {
    *error = L"Import thunk is out of range"; return false;
   }
   uint64_t function = 0;
   if (*ilt & IMAGE_ORDINAL_FLAG64) {
    if (!exports->ResolveOrdinal(process, pid, (uint16_t)(*ilt & 0xFFFF), cache, &function, error, 0)) return false;
   } else {
    uint32_t nameRva = (uint32_t)(*ilt & 0x7FFFFFFF);
    if ((uint64_t)nameRva + sizeof(IMAGE_IMPORT_BY_NAME) > image.size()) { *error = L"Import name is out of range"; return false; }
    const auto* byName = (const IMAGE_IMPORT_BY_NAME*)(image.data() + nameRva);
    if (!exports->ResolveName(process, pid, (const char*)byName->Name, cache, &function, error, 0)) return false;
   }
   if (!function) { *error = L"Import resolved to a null address"; return false; }
   *iat = function;
  }
 }
 return true;
}

struct TlsInfo {
 bool present = false;
 uint32_t indexRva = 0;
 uint32_t templateRva = 0;
 uint32_t size = 0;
 uint32_t zero = 0;
 uint32_t alignment = 8;
};

bool ReadTls(const Parsed& parsed, const std::vector<uint8_t>& image, uint64_t actualBase, TlsInfo* tls, std::wstring* error) {
 const IMAGE_DATA_DIRECTORY& dir = parsed.nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
 if (!dir.VirtualAddress) return true;
 if ((uint64_t)dir.VirtualAddress + sizeof(IMAGE_TLS_DIRECTORY64) > image.size()) {
  *error = L"TLS directory is out of range"; return false;
 }
 const auto* entry = (const IMAGE_TLS_DIRECTORY64*)(image.data() + dir.VirtualAddress);
 uint64_t limit = actualBase + image.size();
 if (entry->AddressOfIndex < actualBase || entry->AddressOfIndex + sizeof(uint32_t) > limit) {
  *error = L"TLS index address is out of range"; return false;
 }
 if (entry->StartAddressOfRawData < actualBase || entry->EndAddressOfRawData < entry->StartAddressOfRawData ||
     entry->EndAddressOfRawData > limit) {
  *error = L"TLS template range is invalid"; return false;
 }
 if (entry->AddressOfCallBacks) {
  if (entry->AddressOfCallBacks < actualBase || entry->AddressOfCallBacks + sizeof(uint64_t) > limit) {
   *error = L"TLS callback array is out of range"; return false;
  }
  uint64_t first = *(const uint64_t*)(image.data() + (entry->AddressOfCallBacks - actualBase));
  if (first) { *error = L"Image uses TLS callbacks, which this mapper does not support"; return false; }
 }
 tls->present = true;
 tls->indexRva = (uint32_t)(entry->AddressOfIndex - actualBase);
 tls->templateRva = (uint32_t)(entry->StartAddressOfRawData - actualBase);
 tls->size = (uint32_t)(entry->EndAddressOfRawData - entry->StartAddressOfRawData);
 tls->zero = entry->SizeOfZeroFill;

 tls->alignment = 16;
 for (WORD i = 0; i < parsed.nt->FileHeader.NumberOfSections; ++i) {
  const IMAGE_SECTION_HEADER& section = parsed.sections[i];
  uint64_t span = std::max<uint64_t>(section.Misc.VirtualSize, section.SizeOfRawData);
  if (tls->templateRva < section.VirtualAddress || tls->templateRva >= section.VirtualAddress + span) continue;
  uint32_t encoded = (section.Characteristics >> 20) & 0x0F;
  if (encoded >= 1 && encoded <= 14) tls->alignment = 1u << (encoded - 1);
  break;
 }
 if (tls->alignment < 8) tls->alignment = 8;
 if (tls->alignment > 4096) tls->alignment = 4096;
 return true;
}

DWORD SectionProtection(const IMAGE_SECTION_HEADER& section) {

 if (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) return PAGE_EXECUTE_READ;
 if (section.Characteristics & IMAGE_SCN_MEM_WRITE) return PAGE_READWRITE;
 if (section.Characteristics & IMAGE_SCN_MEM_READ) return PAGE_READONLY;
 return PAGE_NOACCESS;
}

bool ProtectSections(HANDLE process, uint64_t base, const Parsed& parsed, std::wstring* error) {
 for (WORD i = 0; i < parsed.nt->FileHeader.NumberOfSections; ++i) {
  const IMAGE_SECTION_HEADER& section = parsed.sections[i];
  uint64_t size = std::max<uint64_t>(section.Misc.VirtualSize, section.SizeOfRawData);
  if (!size) continue;
  if ((uint64_t)section.VirtualAddress + size > parsed.nt->OptionalHeader.SizeOfImage) {
   *error = L"Section extends past SizeOfImage"; return false;
  }
  DWORD old = 0;
  if (!VirtualProtectEx(process, (LPVOID)(uintptr_t)(base + section.VirtualAddress), (SIZE_T)size, SectionProtection(section), &old)) {
   *error = Win32Error(L"VirtualProtectEx(section)"); return false;
  }
 }
 return true;
}

void RemoteTlsFree(HANDLE process, uint32_t index);

uint32_t RemoteTlsAlloc(HANDLE process) {
 HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
 auto allocate = (LPTHREAD_START_ROUTINE)GetProcAddress(kernel, "TlsAlloc");
 if (!allocate) return kTlsOutOfIndexes;
 HANDLE thread = CreateRemoteThread(process, nullptr, 0, allocate, nullptr, 0, nullptr);
 if (!thread) return kTlsOutOfIndexes;
 DWORD index = kTlsOutOfIndexes;
 if (WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0) GetExitCodeThread(thread, &index);
 CloseHandle(thread);

 if (index == kTlsOutOfIndexes) return kTlsOutOfIndexes;
 return index;
}

void RemoteTlsFree(HANDLE process, uint32_t index) {
 if (index == kTlsOutOfIndexes) return;
 HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
 auto release = (LPTHREAD_START_ROUTINE)GetProcAddress(kernel, "TlsFree");
 if (!release) return;
 HANDLE thread = CreateRemoteThread(process, nullptr, 0, release, (LPVOID)(uintptr_t)index, 0, nullptr);
 if (!thread) return;
 WaitForSingleObject(thread, 5000);
 CloseHandle(thread);
}

struct RemoteGuard {
 HANDLE process = nullptr;
 void* address = nullptr;
 RemoteGuard(HANDLE owner, void* block) : process(owner), address(block) {}
 ~RemoteGuard() { if (address) VirtualFreeEx(process, address, 0, MEM_RELEASE); }
 RemoteGuard(const RemoteGuard&) = delete;
 RemoteGuard& operator=(const RemoteGuard&) = delete;
 void* Release() { void* value = address; address = nullptr; return value; }
};

struct CodeBuilder {
 std::vector<uint8_t> bytes;
 void U8(uint8_t value) { bytes.push_back(value); }
 void U32(uint32_t value) { for (int i = 0; i < 4; ++i) bytes.push_back((uint8_t)(value >> (i * 8))); }
 void U64(uint64_t value) { for (int i = 0; i < 8; ++i) bytes.push_back((uint8_t)(value >> (i * 8))); }
 void MovRax(uint64_t value) { U8(0x48); U8(0xB8); U64(value); }
 void MovRcx(uint64_t value) { U8(0x48); U8(0xB9); U64(value); }
 void MovRdx(uint64_t value) { U8(0x48); U8(0xBA); U64(value); }
 void MovR8(uint64_t value) { U8(0x49); U8(0xB8); U64(value); }
 void MovEcx(uint32_t value) { U8(0xB9); U32(value); }
 void MovEdx(uint32_t value) { U8(0xBA); U32(value); }
 void CallRax() { U8(0xFF); U8(0xD0); }
 void SubRsp(uint8_t value) { U8(0x48); U8(0x83); U8(0xEC); U8(value); }
 void AddRsp(uint8_t value) { U8(0x48); U8(0x83); U8(0xC4); U8(value); }
 void Int3() { U8(0xCC); }
};

std::vector<uint8_t> BuildEntryStub(uint64_t entry, uint64_t base, uint64_t info, uint32_t tlsIndex, uint64_t tlsBlock) {
 HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
 uint64_t setTls = (uint64_t)(uintptr_t)GetProcAddress(kernel, "TlsSetValue");
 uint64_t exitThread = (uint64_t)(uintptr_t)GetProcAddress(kernel, "ExitThread");
 CodeBuilder code;
 if (tlsIndex != kTlsOutOfIndexes && tlsBlock) {
  code.MovEcx(tlsIndex);
  code.MovRdx(tlsBlock);
  code.MovRax(setTls);
  code.SubRsp(0x28);
  code.CallRax();
  code.AddRsp(0x28);
 }
 code.MovRcx(base);
 code.MovEdx(1);
 code.MovR8(info);
 code.MovRax(entry);
 code.SubRsp(0x28);
 code.CallRax();
 code.AddRsp(0x28);
 code.U8(0x89); code.U8(0xC1);
 code.MovRax(exitThread);
 code.SubRsp(0x28);
 code.CallRax();
 code.Int3();
 return code.bytes;
}

}

uint64_t Hash(const void* data, size_t size) {
 const auto* bytes = (const uint8_t*)data;
 uint64_t hash = 1469598103934665603ull;
 for (size_t i = 0; i < size; ++i) { hash ^= bytes[i]; hash *= 1099511628211ull; }
 return hash;
}

std::wstring StateName(DWORD pid) {
 return L"Local\\MinecraftUI.Image." + std::to_wstring(pid);
}

bool OpenState(DWORD pid, bool create, HANDLE* handle, ImageState** view, std::wstring* error) {
 std::wstring name = StateName(pid);
 HANDLE mapping = create
  ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(ImageState), name.c_str())
  : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
 if (!mapping) {
  *error = Win32Error(create ? L"CreateFileMapping(image state)" : L"OpenFileMapping(image state)");
  return false;
 }
 auto* state = (ImageState*)MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ImageState));
 if (!state) {
  *error = Win32Error(L"MapViewOfFile(image state)");
  CloseHandle(mapping);
  return false;
 }
 if (state->magic != kStateMagic || state->version != kStateVersion) {
  state->magic = kStateMagic;
  state->version = kStateVersion;
  state->state = (LONG)State::Unmapped;
  state->pid = pid;
  state->base = 0;
  state->size = 0;
  state->buildHash = 0;
 }
 *handle = mapping;
 *view = state;
 return true;
}

void CloseState(HANDLE handle, ImageState* view) {
 if (view) UnmapViewOfFile(view);
 if (handle) CloseHandle(handle);
}

bool WaitUnmapped(DWORD pid, uint32_t timeoutMs, std::wstring* error) {
 HANDLE mapping = nullptr;
 ImageState* state = nullptr;
 if (!OpenState(pid, false, &mapping, &state, error)) {
  error->clear();
  return true;
 }
 uint64_t started = GetTickCount64();
 bool done = false;
 while (GetTickCount64() - started < timeoutMs) {
  if (InterlockedCompareExchange(&state->state, 0, 0) == (LONG)State::Unmapped) { done = true; break; }
  Sleep(20);
 }
 CloseState(mapping, state);
 if (!done) *error = L"The previous image is still mapped";
 return done;
}

bool Inject(HANDLE process, DWORD pid, const void* dll, size_t dllSize, Result* result, std::wstring* error) {
 return InjectEx(process, pid, dll, dllSize, result, error, Options{});
}

bool InjectEx(HANDLE process, DWORD pid, const void* dll, size_t dllSize, Result* result, std::wstring* error, const Options& options) {
 if (!process || !dll || !dllSize || !result) { *error = L"Invalid injection arguments"; return false; }
 Parsed parsed;
 if (!ParseImage(dll, dllSize, &parsed, error)) return false;
 const uint64_t preferred = parsed.nt->OptionalHeader.ImageBase;
 const uint32_t imageSize = parsed.nt->OptionalHeader.SizeOfImage;
 void* remote = VirtualAllocEx(process, (LPVOID)(uintptr_t)preferred, imageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!remote) remote = VirtualAllocEx(process, nullptr, imageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!remote) { *error = Win32Error(L"VirtualAllocEx(image)"); return false; }
 RemoteGuard imageGuard(process, remote);
 std::vector<uint8_t> image;
 if (!BuildImage(parsed, &image, error)) return false;
 if ((uint64_t)(uintptr_t)remote != preferred && !ApplyRelocations(image, preferred, (uint64_t)(uintptr_t)remote, error)) return false;
 TlsInfo tls;
 if (!ReadTls(parsed, image, (uint64_t)(uintptr_t)remote, &tls, error)) return false;
 uint32_t tlsIndex = kTlsOutOfIndexes;
 uint32_t encodedIndex = 0;
 uint32_t tebDisplacement = kTebSelfOffset;
 if (tls.present) {
  tlsIndex = RemoteTlsAlloc(process);
  if (tlsIndex == kTlsOutOfIndexes) {
   *error = L"TlsAlloc failed in the target process";
   return false;
  }

  if (tlsIndex < kTlsLowLimit) {
   encodedIndex = tlsIndex + kTlsSlotsBias;
   tebDisplacement = kTebSelfOffset;
  } else {
   encodedIndex = tlsIndex - kTlsLowLimit;
   tebDisplacement = (uint32_t)kTebTlsExpansionOffset;
  }
 }
 int patched = PatchTlsAccess(parsed, image, tebDisplacement, error);
 if (patched < 0) { RemoteTlsFree(process, tlsIndex); return false; }
 if (tls.present && !patched) { RemoteTlsFree(process, tlsIndex); *error = L"TLS is present but no x64 TLS access sites were found"; return false; }
 if (!tls.present && patched) { RemoteTlsFree(process, tlsIndex); *error = L"TLS access sites exist without a TLS directory"; return false; }
 if (!ResolveImports(process, pid, parsed, image, error)) { RemoteTlsFree(process, tlsIndex); return false; }
 if (!WriteExact(process, (uint64_t)(uintptr_t)remote, image.data(), image.size())) {
  RemoteTlsFree(process, tlsIndex);
  *error = Win32Error(L"WriteProcessMemory(image)"); return false;
 }
 RemoteGuard tlsBlock(process, nullptr);
 if (tls.present) {
  if (!WriteExact(process, (uint64_t)(uintptr_t)remote + tls.indexRva, &encodedIndex, sizeof(encodedIndex))) {
   *error = Win32Error(L"WriteProcessMemory(TLS index)"); RemoteTlsFree(process, tlsIndex); return false;
  }
  uint32_t total = std::max<uint32_t>(tls.size + tls.zero, 8);
  tlsBlock.address = VirtualAllocEx(process, nullptr, total, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!tlsBlock.address) { *error = Win32Error(L"VirtualAllocEx(TLS block)"); RemoteTlsFree(process, tlsIndex); return false; }
  std::vector<uint8_t> block(total, 0);
  if (tls.size) std::memcpy(block.data(), image.data() + tls.templateRva, tls.size);
  if (!WriteExact(process, (uint64_t)(uintptr_t)tlsBlock.address, block.data(), block.size())) {
   *error = Win32Error(L"WriteProcessMemory(TLS block)"); RemoteTlsFree(process, tlsIndex); return false;
  }
 }
 MapInfo info{};
 info.magic = kInfoMagic;
 info.version = kInfoVersion;
 info.base = (uint64_t)(uintptr_t)remote;
 info.size = imageSize;
 info.entryPoint = info.base + parsed.nt->OptionalHeader.AddressOfEntryPoint;
 info.tlsIndex = tls.present ? tlsIndex : kTlsOutOfIndexes;
 info.tlsTemplate = tls.present ? info.base + tls.templateRva : 0;
 info.tlsSize = tls.size;
 info.tlsZero = tls.zero;
 info.tlsAlignment = tls.alignment;
 const IMAGE_DATA_DIRECTORY& exceptions = parsed.nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
 info.exceptionTable = exceptions.VirtualAddress ? info.base + exceptions.VirtualAddress : 0;
 info.exceptionCount = exceptions.Size / sizeof(RUNTIME_FUNCTION);
 void* infoRemote = VirtualAllocEx(process, nullptr, sizeof(info), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!infoRemote) { *error = Win32Error(L"VirtualAllocEx(MapInfo)"); RemoteTlsFree(process, tlsIndex); return false; }
 RemoteGuard infoGuard(process, infoRemote);
 if (!WriteExact(process, (uint64_t)(uintptr_t)infoRemote, &info, sizeof(info))) {
  *error = Win32Error(L"WriteProcessMemory(MapInfo)"); RemoteTlsFree(process, tlsIndex); return false;
 }
 std::vector<uint8_t> stub = BuildEntryStub(info.entryPoint, info.base, (uint64_t)(uintptr_t)infoRemote,
  tls.present ? tlsIndex : kTlsOutOfIndexes, (uint64_t)(uintptr_t)tlsBlock.address);
 void* stubRemote = VirtualAllocEx(process, nullptr, kPageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
 if (!stubRemote) { *error = Win32Error(L"VirtualAllocEx(entry stub)"); RemoteTlsFree(process, tlsIndex); return false; }
 RemoteGuard stubGuard(process, stubRemote);
 if (!WriteExact(process, (uint64_t)(uintptr_t)stubRemote, stub.data(), stub.size())) {
  *error = Win32Error(L"WriteProcessMemory(entry stub)"); RemoteTlsFree(process, tlsIndex); return false;
 }
 DWORD old = 0;
 if (!VirtualProtectEx(process, stubRemote, kPageSize, PAGE_EXECUTE_READ, &old)) {
  *error = Win32Error(L"VirtualProtectEx(entry stub)"); RemoteTlsFree(process, tlsIndex); return false;
 }
 if (!ProtectSections(process, info.base, parsed, error)) { RemoteTlsFree(process, tlsIndex); return false; }
 HANDLE thread = CreateRemoteThread(process, nullptr, 0, (LPTHREAD_START_ROUTINE)stubRemote, nullptr, 0, nullptr);
 if (!thread) { *error = Win32Error(L"CreateRemoteThread(DllMain)"); RemoteTlsFree(process, tlsIndex); return false; }
 DWORD wait = WaitForSingleObject(thread, 30000);
 DWORD exitCode = 0;
 if (wait == WAIT_OBJECT_0) GetExitCodeThread(thread, &exitCode);
 CloseHandle(thread);
 result->base = info.base;
 result->size = imageSize;
 result->buildHash = Hash(dll, dllSize);
 if (wait != WAIT_OBJECT_0) {

  imageGuard.Release();
  tlsBlock.Release();
  infoGuard.Release();
  stubGuard.Release();
  *error = L"DllMain did not finish within 30 seconds; the image was left mapped";
  return true;
 }
 if (exitCode != 1) {
  *error = L"DllMain failed (thread exit code " + std::to_wstring(exitCode) + L")";
  RemoteTlsFree(process, tlsIndex);
  return false;
 }
 imageGuard.Release();
 uint32_t wipe = (uint32_t)std::min<uint64_t>(AlignUp(parsed.nt->OptionalHeader.SizeOfHeaders, kPageSize), imageSize);
 if (options.wipeHeaders) {
  Stealth::WipeHeaders(process, info.base, wipe, nullptr);
 } else {
  std::vector<uint8_t> zeros(wipe, 0);
  if (WriteExact(process, info.base, zeros.data(), zeros.size())) {
   VirtualProtectEx(process, (LPVOID)(uintptr_t)info.base, wipe, PAGE_READONLY, &old);
  }
 }
 if (options.unlinkPeb) Stealth::UnlinkFromPeb(process, info.base, nullptr);
 return true;
}

}
