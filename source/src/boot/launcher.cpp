#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <objbase.h>
#include <cstring>
#include <cwchar>
#include <limits>
#include "session.h"
#include "manual_map.h"
#include "payload_fetch.h"
#include "xor_pack.h"
#include "launcher_gui.h"
Session session;
std::string Utf8(const std::wstring& value){
 int count=WideCharToMultiByte(CP_UTF8,0,value.data(),(int)value.size(),nullptr,0,nullptr,nullptr);
 std::string result(count,'\0');
 if(count)WideCharToMultiByte(CP_UTF8,0,value.data(),(int)value.size(),result.data(),count,nullptr,nullptr);
 return result;
}
std::wstring Extract() {
 HMODULE self=GetModuleHandleW(nullptr);
 HRSRC resource=FindResourceW(self,MAKEINTRESOURCEW(101),MAKEINTRESOURCEW(10));
 DWORD size=resource?SizeofResource(self,resource):0;
 HGLOBAL loaded=resource?LoadResource(self,resource):nullptr;
 const void* data=loaded?LockResource(loaded):nullptr;
 if(!data || !size){std::cout<<"Embedded DLL is missing.\n";return {};}
 wchar_t temp[32768]{}, guidText[64]{};GUID guid{};
 if(!GetTempPathW(32768,temp)||FAILED(CoCreateGuid(&guid)))return {};
 StringFromGUID2(guid,guidText,64);
 std::wstring folder=std::wstring(temp)+L"MinecraftUI-"+guidText;
 if(!CreateDirectoryW(folder.c_str(),nullptr))return {};
 std::wstring path=folder+L"\\MinecraftUI.dll";
 HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 DWORD written=0;
 bool ok=file!=INVALID_HANDLE_VALUE && WriteFile(file,data,size,&written,nullptr) && written==size;
 if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
 if(!ok){DeleteFileW(path.c_str());RemoveDirectoryW(folder.c_str());return {};}
 return path;
}
struct Target { DWORD pid; std::wstring title; };
struct EventHandle { HANDLE value; ~EventHandle(){if(value)CloseHandle(value);} };
std::vector<Target> targets;
DWORD wantedPid=0;

std::wstring backendUrl;
std::wstring backendToken;
bool stealth=false;
std::wstring payloadPath;
BOOL CALLBACK Find(HWND w, LPARAM) {
 wchar_t cls[128]{}, title[512]{};
 GetClassNameW(w,cls,128); GetWindowTextW(w,title,512);
 if (IsWindowVisible(w) && std::wstring(cls)==L"GLFW30" && std::wstring(title).find(L"1.21.11")!=std::wstring::npos) {
  DWORD pid{}; GetWindowThreadProcessId(w,&pid); if(wantedPid&&pid!=wantedPid)return TRUE;
  targets.push_back({pid,title});
 }
 return TRUE;
}
uintptr_t Module(DWORD pid, const wchar_t* name, std::wstring* path=nullptr) {
 HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
 if(snap==INVALID_HANDLE_VALUE) return 0;
 MODULEENTRY32W m{}; m.dwSize=sizeof(m); uintptr_t base=0;
 if(Module32FirstW(snap,&m)) do {if(!_wcsicmp(m.szModule,name)){base=(uintptr_t)m.modBaseAddr;if(path)*path=m.szExePath;break;}} while(Module32NextW(snap,&m));
 CloseHandle(snap); return base;
}
bool SameBuild(const std::wstring& path){
 HMODULE self=GetModuleHandleW(nullptr);
 HRSRC resource=FindResourceW(self,MAKEINTRESOURCEW(101),MAKEINTRESOURCEW(10));
 if(!resource)return false;
 DWORD size=SizeofResource(self,resource);const void* data=LockResource(LoadResource(self,resource));
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
 if(file==INVALID_HANDLE_VALUE)return false;
 LARGE_INTEGER bytes{};DWORD read=0;std::vector<char> content(size);
 bool ok=GetFileSizeEx(file,&bytes)&&bytes.QuadPart==size&&ReadFile(file,content.data(),size,&read,nullptr)&&read==size&&data&&std::memcmp(data,content.data(),size)==0;
 CloseHandle(file);return ok;
}
struct StateGuard { HANDLE handle; ManualMap::ImageState* view; ~StateGuard(){ManualMap::CloseState(handle,view);} };

std::wstring Win32Text(const wchar_t* what){return std::wstring(what)+L" (error "+std::to_wstring(GetLastError())+L")";}

uintptr_t RemoteProc(DWORD pid, HMODULE localBase, const char* name, std::wstring* error){
 BYTE* proc=(BYTE*)GetProcAddress(localBase,name);
 if(!proc){*error=L"Local export not found: "+std::wstring(name,name+strlen(name));return 0;}
 HMODULE owner=nullptr;
 if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCWSTR)proc,&owner)||!owner){
  *error=L"Cannot identify the module that owns the local export";return 0;
 }
 wchar_t file[32768]{};GetModuleFileNameW(owner,file,32768);
 const wchar_t* base=std::wcsrchr(file,L'\\');base=base?base+1:file;
 uintptr_t target=Module(pid,base);
 if(!target){*error=L"The target process has no "+std::wstring(base);return 0;}
 return target+(uintptr_t)(proc-(BYTE*)owner);
}

bool LoadInTarget(HANDLE process, DWORD pid, const std::wstring& path, std::wstring* error){
 uintptr_t load=RemoteProc(pid,GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW",error);
 if(!load)return false;
 size_t bytes=(path.size()+1)*sizeof(wchar_t);
 void* remote=VirtualAllocEx(process,nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 if(!remote){*error=Win32Text(L"VirtualAllocEx(path)");return false;}
 SIZE_T written=0;
 bool ok=WriteProcessMemory(process,remote,path.c_str(),bytes,&written)&&written==bytes;
 HANDLE thread=nullptr;
 if(!ok)*error=Win32Text(L"WriteProcessMemory(path)");
 else if(!(thread=CreateRemoteThread(process,nullptr,0,(LPTHREAD_START_ROUTINE)load,remote,0,nullptr)))*error=Win32Text(L"CreateRemoteThread(LoadLibraryW)");
 DWORD code=0;
 if(thread){
  if(WaitForSingleObject(thread,30000)==WAIT_OBJECT_0)GetExitCodeThread(thread,&code);
  else *error=L"LoadLibraryW timed out in the target process";
  CloseHandle(thread);
 }
 VirtualFreeEx(process,remote,0,MEM_RELEASE);
 if(!code){if(error->empty())*error=L"LoadLibraryW failed in the target process";return false;}
 return true;
}

int Run(bool loader, std::string* guiOut = nullptr) {
 auto emit = [&](const std::string& msg) {
  if (guiOut) *guiOut = msg;
  else std::cout << msg << "\n";
 };
 targets.clear();
 EnumWindows(Find,0);
 if(targets.empty()){emit(wantedPid?"No Minecraft 1.21.11 window belongs to that PID.":"Open Minecraft Java 1.21.11 first (standard OpenGL renderer).");return 1;}
 size_t n=0;
 if(!guiOut){
  for(size_t i=0;i<targets.size();++i) std::cout<<i+1<<") "<<Utf8(targets[i].title)<<" PID "<<targets[i].pid<<"\n";
  if(targets.size()>1){std::cout<<"Choose number: ";size_t choice; if(!(std::cin>>choice)||choice<1||choice>targets.size())return 1;n=choice-1;std::cin.ignore((std::numeric_limits<std::streamsize>::max)(),'\n');}
 }
 DWORD pid=targets[n].pid;
 HMODULE self=GetModuleHandleW(nullptr);
 HRSRC resource=FindResourceW(self,MAKEINTRESOURCEW(101),MAKEINTRESOURCEW(10));
 DWORD dllSize=resource?SizeofResource(self,resource):0;
 HGLOBAL payload=resource?LoadResource(self,resource):nullptr;
 const void* dll=payload?LockResource(payload):nullptr;

 std::vector<uint8_t> memoryPayload;
 if(!payloadPath.empty()){
  HANDLE file=CreateFileW(payloadPath.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  if(file==INVALID_HANDLE_VALUE){emit("Cannot open payload file.");return 1;}
  LARGE_INTEGER bytes{};DWORD read=0;
  if(GetFileSizeEx(file,&bytes)&&bytes.QuadPart>0&&bytes.QuadPart<0x10000000){
   memoryPayload.resize((size_t)bytes.QuadPart);
   if(ReadFile(file,memoryPayload.data(),(DWORD)memoryPayload.size(),&read,nullptr)&&read==memoryPayload.size()){}
   else memoryPayload.clear();
  }
  CloseHandle(file);
  if(memoryPayload.empty()){emit("Cannot read payload file.");return 1;}
 }
 if(!backendUrl.empty()){
  PayloadFetch::Request req;
  req.url=backendUrl;
  req.token=backendToken.empty()?PayloadFetch::FreshToken(16):backendToken;
  std::wstring fetchError;
  if(!PayloadFetch::FetchPayload(req,&memoryPayload,&fetchError)){
   emit("Backend payload fetch failed: "+Utf8(fetchError));return 1;
  }
  if(memoryPayload.empty()){emit("Backend returned an empty payload.");return 1;}
 }
 if(!memoryPayload.empty()){dll=memoryPayload.data();dllSize=(DWORD)memoryPayload.size();}
 if(!dll||!dllSize){emit("Embedded DLL is missing.");return 1;}
 uint64_t buildHash=ManualMap::Hash(dll,dllSize);
 std::wstring existing;
 if(Module(pid,L"MinecraftUI.dll",&existing)){
  if(loader){
   if(SameBuild(existing)){emit("Already loaded. Press Right Alt in game to open.");return 0;}
   emit("A different DLL build is already loaded. Restart Minecraft.");return 3;
  }

  if(SameBuild(existing)){emit("Loader build already loaded. Restart Minecraft.");return 3;}
  if(!session.Open(pid)){emit("Cannot inspect the existing session.");return 4;}
  if(session.Alive()&&!session.Owns()){emit("Another launcher is still open. Close it first.");return 4;}
  emit("Waiting for previous DLL to unload...");
  for(int i=0;i<500&&Module(pid,L"MinecraftUI.dll");++i)Sleep(10);
  if(Module(pid,L"MinecraftUI.dll")){
   emit("Older DLL did not unload. Restart Minecraft.");return 3;
  }
 }
 HANDLE stateHandle=nullptr;
 ManualMap::ImageState* state=nullptr;
 std::wstring stateError;
 if(!ManualMap::OpenState(pid,true,&stateHandle,&state,&stateError)){
  emit("Cannot open image state: "+Utf8(stateError));return 1;
 }
 StateGuard stateGuard{stateHandle,state};
 LONG imageState=InterlockedCompareExchange(&state->state,0,0);
 if(imageState!=(LONG)ManualMap::State::Unmapped){
  if(loader){emit("Manual-mapped build already injected. Restart Minecraft.");return 3;}
  if(!session.Open(pid)){emit("Cannot inspect the existing session.");return 4;}
  if(session.Alive()&&!session.Owns()){emit("Another launcher is still open. Close it first.");return 4;}

  for(int i=0;i<300&&imageState!=(LONG)ManualMap::State::Unmapped;++i){
   Sleep(10);
   imageState=InterlockedCompareExchange(&state->state,0,0);
  }
  if(imageState!=(LONG)ManualMap::State::Unmapped){
   if(state->buildHash && state->buildHash!=buildHash){emit("Different build already injected. Restart Minecraft.");return 3;}
   emit("Already injected. Press Right Alt in game to open.");return 0;
  }
 }
 if(!session.Open(pid)||!session.Claim()){emit("Another launcher owns this session.");return 4;}
 std::wstring eventName=L"Local\\MinecraftUI.Frame."+std::to_wstring(pid);
 EventHandle frame{CreateEventW(nullptr,TRUE,FALSE,eventName.c_str())};
 if(!frame.value){emit("Cannot create render status event.");return 1;}
 if(!Module(pid,L"glfw.dll") || !Module(pid,L"opengl32.dll")){emit("GLFW/OpenGL modules not found.");return 1;}
 HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ,FALSE,pid);
 if(!process){emit("OpenProcess failed: "+std::to_string(GetLastError()));return 1;}
 USHORT machine=0,native=0;
 if(!IsWow64Process2(process,&machine,&native)||machine!=IMAGE_FILE_MACHINE_UNKNOWN||native!=IMAGE_FILE_MACHINE_AMD64){CloseHandle(process);emit("An x64 game process is required.");return 1;}
 if(loader){

  std::wstring persistName=L"Local\\MinecraftUI.Persist."+std::to_wstring(pid);
  EventHandle persist{CreateEventW(nullptr,TRUE,FALSE,persistName.c_str())};
  if(!persist.value){CloseHandle(process);emit("Cannot create persist event.");return 1;}
  std::wstring dllPath=Extract();
  if(dllPath.empty()){CloseHandle(process);emit("Cannot extract embedded DLL.");return 1;}
  std::wstring error;
  if(!LoadInTarget(process,pid,dllPath,&error)){
   CloseHandle(process);
   emit("Injection failed: "+Utf8(error));
   return 1;
  }
  CloseHandle(process);
  if(WaitForSingleObject(frame.value,10000)!=WAIT_OBJECT_0){
   emit("DLL loaded, no UI frame yet. Restore the game window.");return 2;
  }
  emit("Injected! Press Right Alt in game to open.");return 0;
 }
 state->buildHash=buildHash;
 state->base=0;
 state->size=0;
 InterlockedExchange(&state->state,(LONG)ManualMap::State::Mapping);
 ManualMap::Result result;
 std::wstring error;
 ManualMap::Options mapOptions;
 if(stealth){ mapOptions.wipeHeaders=true; mapOptions.unlinkPeb=true; }
 bool injected=ManualMap::InjectEx(process,pid,dll,dllSize,&result,&error,mapOptions);
 if(!injected){

  if(InterlockedCompareExchange(&state->state,0,0)==(LONG)ManualMap::State::Mapping)InterlockedExchange(&state->state,(LONG)ManualMap::State::Unmapped);
  CloseHandle(process);
  emit("Injection failed: "+Utf8(error));
  return 1;
 }
 state->buildHash=buildHash;
 CloseHandle(process);
 if(WaitForSingleObject(frame.value,10000)!=WAIT_OBJECT_0){emit("Image mapped, no UI frame yet. Restore the game window.");return 2;}
 emit("Injected! Press Right Alt in game to open.");return 0;
}

int RunFromGui(bool loader, std::string* outMsg) {
 return Run(loader, outMsg);
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
 int argc = __argc;
 char** argv = __argv;
 bool loader = false;
 bool cli = false;
 int captureStage = -1;
 for (int i = 1; i < argc; ++i) {
  std::string arg = argv[i];
  if (arg == "--cli") cli = true;
  else if (arg == "--extract-only") {
   if (AttachConsole(ATTACH_PARENT_PROCESS)) { FILE* f = nullptr; freopen_s(&f, "CONOUT$", "w", stdout); }
   SetConsoleOutputCP(CP_UTF8);
   auto path = Extract();
   std::cout << Utf8(path) << "\n";
   return path.empty() ? 1 : 0;
  }
  else if (arg == "--list") {
   if (AttachConsole(ATTACH_PARENT_PROCESS)) { FILE* f = nullptr; freopen_s(&f, "CONOUT$", "w", stdout); }
   SetConsoleOutputCP(CP_UTF8);
   EnumWindows(Find, 0);
   for (const auto& t : targets) std::cout << "PID " << t.pid << ": " << Utf8(t.title) << "\n";
   return targets.empty() ? 1 : 0;
  }
  else if (arg == "--capture-launcher" && i + 1 < argc) { captureStage = std::atoi(argv[++i]); }
  else if (arg == "--loader") loader = true;
  else if (arg == "--manual") loader = false;
  else if (arg == "--pid" && i + 1 < argc) { wantedPid = (DWORD)std::stoul(argv[++i]); cli = true; }
  else if (arg == "--stealth") stealth = true;
  else if (arg == "--backend" && i + 1 < argc) { int len = MultiByteToWideChar(CP_UTF8, 0, argv[++i], -1, nullptr, 0); backendUrl.resize(len ? len - 1 : 0); if (len > 1) MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, backendUrl.data(), len); }
  else if (arg == "--backend-token" && i + 1 < argc) { int len = MultiByteToWideChar(CP_UTF8, 0, argv[++i], -1, nullptr, 0); backendToken.resize(len ? len - 1 : 0); if (len > 1) MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, backendToken.data(), len); }
  else if (arg == "--payload" && i + 1 < argc) { int len = MultiByteToWideChar(CP_UTF8, 0, argv[++i], -1, nullptr, 0); payloadPath.resize(len ? len - 1 : 0); if (len > 1) MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, payloadPath.data(), len); }
 }
 if (cli) {
  if (AttachConsole(ATTACH_PARENT_PROCESS) || AllocConsole()) {
   FILE* f = nullptr; freopen_s(&f, "CONOUT$", "w", stdout); freopen_s(&f, "CONIN$", "r", stdin);
  }
  SetConsoleOutputCP(CP_UTF8);
  int r = Run(loader);
  std::cout << (r == 0 ? "This console can be closed; the overlay keeps running in the game.\n" : "Press Enter to close...\n");
  std::cin.clear(); std::cin.get();
  return r;
 }
 return LauncherGui::Run(loader, &RunFromGui, captureStage);
}
