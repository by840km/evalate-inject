#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <gl/GL.h>
#include <commctrl.h>
#include <atomic>
#include <tlhelp32.h>
#include "callback_lifetime.h"
#include <mutex>
#include <string>
#include <fstream>
#include <filesystem>
#include "render_state.h"
#include "session.h"
#include "runtime.h"
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl3.h"
#include "menu.h"
#include "client.h"
#include "combat.h"
#include "visuals.h"
#include "overlay.h"
#include "jvm_bridge.h"
#include "jni_observer.h"
#include "manual_map.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);
namespace {
using Swap=BOOL(WINAPI*)(HDC);
Swap original{};
HWND window{};
HMODULE selfModule{};
uintptr_t selfBase{};
uint32_t selfSize{};
HDC gameDc{};
DWORD renderThread=0;
UINT cleanupMessage=0;
constexpr UINT_PTR subclassId=0x4d435549;
std::atomic<bool> stopping{false},cleanupDone{false};
bool everStarted=false,win32Initialized=false,glInitialized=false,menuInitialized=false;
unsigned renderDepth=0,inputDepth=0;
struct DepthScope {unsigned& depth;explicit DepthScope(unsigned& value):depth(value){++depth;}~DepthScope(){--depth;}};
bool CleanupOnGameThread(bool fromCleanupMsg=false);
HGLRC gameContext{};
ImGuiContext* context{};
std::recursive_mutex guard;
Session session;
Runtime runtime;
bool ready=false, signalled=false, installed=false, persistent=false, drawFrame=true, cursorForced=false;
void Log(const std::string& message){
 wchar_t temp[32768]{};GetTempPathW(32768,temp);
 std::filesystem::path path=std::filesystem::path(temp)/(L"MinecraftUI-"+std::to_wstring(GetCurrentProcessId())+L".log");
 std::ofstream(path,std::ios::app)<<message<<"\n";
}
void SignalFrame(){
 if(signalled)return;
 std::wstring name=L"Local\\MinecraftUI.Frame."+std::to_wstring(GetCurrentProcessId());
 HANDLE event=OpenEventW(EVENT_MODIFY_STATE,FALSE,name.c_str());
 if(event){SetEvent(event);CloseHandle(event);signalled=true;}
}
bool IsGuiMoveKey(WPARAM wp){
 return wp=='W'||wp=='A'||wp=='S'||wp=='D'||wp==VK_SPACE||wp==VK_SHIFT||wp==VK_CONTROL||wp==VK_LSHIFT||wp==VK_RSHIFT||wp==VK_LCONTROL||wp==VK_RCONTROL;
}
LRESULT CALLBACK Input(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
 CallbackLifetime::Lease callback;
 if(!ManualMap::EnsureThreadTls())return DefSubclassProc(w,msg,wp,lp);
 std::lock_guard<std::recursive_mutex> lock(guard);
 DepthScope inputScope(inputDepth);
 if(msg==cleanupMessage&&stopping.load()){CleanupOnGameThread(true);return 0;}

 if(!stopping.load()&&(msg==WM_KILLFOCUS||(msg==WM_ACTIVATE&&LOWORD(wp)==WA_INACTIVE)||(msg==WM_SIZE&&wp==SIZE_MINIMIZED)))Overlay::Suspend();
 if(!stopping.load()&&ready && runtime.Running()){
  if(msg==WM_INPUT){RAWINPUT input{};UINT size=sizeof(input);if(GetRawInputData((HRAWINPUT)lp,RID_INPUT,&input,&size,sizeof(RAWINPUTHEADER))!=(UINT)-1&&input.header.dwType==RIM_TYPEMOUSE&&(input.data.mouse.lLastX||input.data.mouse.lLastY))Combat::MouseMoved();}
  if(!Menu::IsVisible()&&Combat::BlocksInventoryClick()&&(msg==WM_LBUTTONDOWN||msg==WM_RBUTTONDOWN||msg==WM_MBUTTONDOWN||msg==WM_LBUTTONDBLCLK||msg==WM_RBUTTONDBLCLK))return 0;
  bool capture=Menu::IsVisible() && GetForegroundWindow()==w;
  bool wantText=false;
  {
   ImGuiContext* saved=ImGui::GetCurrentContext();ImGui::SetCurrentContext(context);
   ImGui_ImplWin32_WndProcHandler(w,msg,wp,lp);
   wantText=ImGui::GetIO().WantTextInput;
   ImGui::SetCurrentContext(saved);
  }
  if(capture && msg==WM_SETCURSOR && LOWORD(lp)==HTCLIENT){
   SetCursor(LoadCursorA(nullptr,IDC_ARROW));
   return TRUE;
  }
  if(capture && msg==WM_SYSCOMMAND && (wp&0xfff0)==SC_KEYMENU)return 0;
  if(capture && !wantText && (msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN) && IsGuiMoveKey(wp) && Client::State().Get("gui_move").running){
   return DefSubclassProc(w,msg,wp,lp);
  }

  if(capture && ((msg>=WM_MOUSEFIRST && msg<=WM_MOUSELAST)||msg==WM_INPUT||msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN||msg==WM_CHAR))return 0;
 }
 return DefSubclassProc(w,msg,wp,lp);
}
bool StartUI(){
 Log("StartUI: enter");
 if(GetWindowThreadProcessId(window,nullptr)!=GetCurrentThreadId()){Log("Window/render thread mismatch; refusing cross-thread input hook");return false;}
 everStarted=true;renderThread=GetCurrentThreadId();
 IMGUI_CHECKVERSION();context=ImGui::CreateContext();
 ImGui::GetIO().IniFilename=nullptr;
 ImGui::GetIO().ConfigFlags|=ImGuiConfigFlags_NoMouseCursorChange;
 if(!ImGui_ImplWin32_InitForOpenGL(window)){ImGui::DestroyContext(context);context=nullptr;Log("Win32 init failed");return false;}
 win32Initialized=true;
 if(!ImGui_ImplOpenGL3_Init("#version 150")){
  ImGui_ImplWin32_Shutdown();win32Initialized=false;ImGui::DestroyContext(context);context=nullptr;Log("OpenGL init failed");return false;
 }
 glInitialized=true;
 Log("StartUI: binding modules");
 Combat::Bind(Client::State());
 Log("StartUI: initializing menu");
 Menu::Init(100);menuInitialized=true;Menu::SetInGame(true);Menu::SetVisible(false);
 Menu::SetUnhookHandler([]{stopping.store(true,std::memory_order_release);});
 if(!installed){
  if(!SetWindowSubclass(window,Input,subclassId,0)){
   Menu::Shutdown();menuInitialized=false;ImGui_ImplOpenGL3_Shutdown();glInitialized=false;ImGui_ImplWin32_Shutdown();win32Initialized=false;ImGui::DestroyContext(context);context=nullptr;Log("Input subclass failed");return false;
  }
  installed=true;
 }
 ready=true;signalled=false;Log("Runtime started: RALT GUI");return true;
}
void StopUI(){

 ready=false;
 if(cursorForced){ShowCursor(FALSE);cursorForced=false;}
 for(auto& module:Client::State().modules){
  if(module.running){
   module.running=false;
   if(module.onStop)module.onStop();
  }
  module.onStart=nullptr;
  module.onStop=nullptr;
 }
 Visuals::Shutdown();
 Menu::SetUnhookHandler(nullptr);
 if(menuInitialized){Menu::Shutdown();menuInitialized=false;}
 Client::ShutdownWrites();
 Overlay::Shutdown();
 if(glInitialized){ImGui_ImplOpenGL3_Shutdown();glInitialized=false;}
 if(win32Initialized){ImGui_ImplWin32_Shutdown();win32Initialized=false;}
 if(context){ImGui::DestroyContext(context);context=nullptr;}
 signalled=false;
 Log("All registered runtime modules stopped; input passthrough enabled");
}
bool StreamBypassRequested(){
 for(const auto& module:Client::State().modules)if(module.id=="stream_bypass")return module.enabled;
 return false;
}
void FrameUI(){

 static bool reported=false;
 if(!reported&&Overlay::Failed()){reported=true;Log("Stream Bypass overlay unavailable; rendering into the game frame");}
 ImGui_ImplOpenGL3_NewFrame();ImGui_ImplWin32_NewFrame();ImGui::NewFrame();
 bool safe=Menu::SafeMode();
 bool screenOpen=Combat::IsScreenOpen();
 Menu::SetScreenOpen(screenOpen);
 if(!safe && !screenOpen && GetForegroundWindow()==window && ImGui::IsKeyPressed(ImGuiKey_F8,false))Menu::ToggleHud();
 Menu::Frame();

 bool wantCursor=!safe && !screenOpen && Menu::IsVisible() && GetForegroundWindow()==window;
 if(wantCursor){
  ClipCursor(nullptr);
  CURSORINFO ci{sizeof(ci)};
  if(GetCursorInfo(&ci)&&!(ci.flags&CURSOR_SHOWING)){
   while(ShowCursor(TRUE)<0){}
   cursorForced=true;
  }
 }else if(cursorForced){
  ShowCursor(FALSE);
  cursorForced=false;
 }
 ImGui::GetIO().MouseDrawCursor=false;
 Combat::Frame(!safe && !Menu::IsVisible(),window);
 if(!safe && !screenOpen)Visuals::Frame();
 ImGui::Render();
 if(!drawFrame)return;
 ScreenTarget screen;
 if(screen.valid){if(!safe)ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());SignalFrame();}
 static int frames=0;
 if(frames++<3){
  const auto* draw=ImGui::GetDrawData();
  Log("fbo="+std::to_string(screen.framebuffer)+" target="+std::to_string(screen.valid)+" size="+std::to_string(draw->DisplaySize.x)+"x"+std::to_string(draw->DisplaySize.y)+" vertices="+std::to_string(draw->TotalVtxCount)+" gl_error="+std::to_string(glGetError()));
 }
}
bool CleanupOnGameThread(bool fromCleanupMsg){
 if(cleanupDone.load())return true;

 if(renderDepth>1||inputDepth>(fromCleanupMsg?1u:0u)||(renderDepth&&inputDepth))return false;
 if(renderThread&&renderThread!=GetCurrentThreadId())return false;
 HGLRC savedGl=wglGetCurrentContext();HDC savedDc=wglGetCurrentDC();bool switched=false;
 if(glInitialized&&savedGl!=gameContext){
  if(!gameDc||!gameContext||!wglMakeCurrent(gameDc,gameContext))return false;
  switched=true;
 }
 ImGuiContext* saved=ImGui::GetCurrentContext();ImGuiContext* owned=context;
 if(context)ImGui::SetCurrentContext(context);
 struct ContextRestore {
  ImGuiContext* saved; ImGuiContext* owned; HGLRC savedGl; HDC savedDc; bool switched;
  ~ContextRestore(){
   ImGui::SetCurrentContext(saved==owned?nullptr:saved);
   if(switched)wglMakeCurrent(savedDc,savedGl);
  }
 } restore{saved,owned,savedGl,savedDc,switched};
 try {
  if(runtime.Running())runtime.Stop();
  else if(context)StopUI();
  Visuals::Shutdown();
  bool released=Combat::Shutdown();
  bool removed=!installed;
  if(released&&installed){
   if(!fromCleanupMsg&&inputDepth>0)return false;
   removed=!IsWindow(window)||RemoveWindowSubclass(window,Input,subclassId);
   if(removed)installed=false;
  }
  if(!released||!removed)return false;
  cleanupDone.store(true,std::memory_order_release);Log("Client resources released; input subclass removed");return true;
 }catch(const std::exception& error){
  Log(std::string("Cleanup pending: ")+error.what());return false;
 }
}

struct OverlayScope {
 bool active;
 explicit OverlayScope(bool enabled):active(enabled&&Overlay::Begin()){}
 ~OverlayScope(){if(active)Overlay::End();}
 void Present(){if(active)Overlay::Present();}
};
BOOL WINAPI Render(HDC dc){
 CallbackLifetime::Lease callback;
 if(!ManualMap::EnsureThreadTls())return original(dc);

 if(Overlay::IsOwnDc(dc))return original(dc);
 if(stopping.load(std::memory_order_acquire)){
  std::lock_guard<std::recursive_mutex> lock(guard);
  DepthScope renderScope(renderDepth);
  CleanupOnGameThread();
  return original(dc);
 }
 HWND target=WindowFromDC(dc);
 HGLRC current=wglGetCurrentContext();
 wchar_t cls[128]{};if(target)GetClassNameW(target,cls,128);
 const bool gameSwap=current&&target&&std::wstring(cls)==L"GLFW30";
 static bool loggedFirstSwap=false;
 if(gameSwap&&!loggedFirstSwap){loggedFirstSwap=true;Log("Render: first GLFW30 SwapBuffers");}

 const bool bypass=gameSwap?StreamBypassRequested():false;
 auto bypassTarget=[&](){return gameSwap&&(!ready||(target==window&&current==gameContext));};
 const bool overlay=bypassTarget()&&Overlay::Prepare(dc,target,bypass);

 BOOL presented=overlay?original(dc):FALSE;
 {
 std::lock_guard<std::recursive_mutex> lock(guard);
 DepthScope renderScope(renderDepth);
 if(stopping.load())CleanupOnGameThread();
 else {
  if(gameSwap&&bypassTarget()){
   ImGuiContext* saved=ImGui::GetCurrentContext();ImGuiContext* owned=context;
   if(!ManualMap::IsManual()&&!persistent&&!session.Alive()){stopping.store(true);CleanupOnGameThread();}
   else {
    try {
     if(!runtime.Running()){window=target;gameContext=current;gameDc=dc;runtime.Start();}
     if(runtime.Running()){
      OverlayScope scope(overlay);

      drawFrame=overlay?scope.active:(!bypass||Overlay::Failed());
      ImGui::SetCurrentContext(context);runtime.Frame();
      scope.Present();
      drawFrame=true;
     }
    }catch(const std::exception& error){drawFrame=true;Log(std::string("Runtime error: ")+error.what());stopping.store(true);}
   }
   ImGui::SetCurrentContext(saved==owned?nullptr:saved);
  }
 }
 }
 if(!overlay)presented=original(dc);
 return presented;
}

bool ThreadsOutsideImage(){
 if(CallbackLifetime::active.load(std::memory_order_acquire)!=0)return false;

 uintptr_t base=selfBase;
 uintptr_t end=base+selfSize;
 HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(snapshot==INVALID_HANDLE_VALUE)return false;
 THREADENTRY32 entry{};entry.dwSize=sizeof(entry);bool clear=true;
 if(!Thread32First(snapshot,&entry))clear=false;
 else do {
  if(entry.th32OwnerProcessID!=GetCurrentProcessId()||entry.th32ThreadID==GetCurrentThreadId())continue;
  HANDLE thread=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|SYNCHRONIZE,FALSE,entry.th32ThreadID);
  if(!thread){if(GetLastError()!=ERROR_INVALID_PARAMETER)clear=false;if(!clear)break;continue;}
  DWORD suspended=SuspendThread(thread);
  if(suspended==(DWORD)-1){clear=WaitForSingleObject(thread,0)==WAIT_OBJECT_0;}
  else {
   CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL;
   if(!GetThreadContext(thread,&context))clear=WaitForSingleObject(thread,0)==WAIT_OBJECT_0;
   else if(context.Rip>=base&&context.Rip<end)clear=false;
   ResumeThread(thread);
  }
  CloseHandle(thread);if(!clear)break;
 }while(Thread32Next(snapshot,&entry));
 CloseHandle(snapshot);
 return clear&&CallbackLifetime::active.load(std::memory_order_acquire)==0;
}
DWORD WINAPI Start(void*){
 if(!ManualMap::EnsureThreadTls()){ManualMap::MarkFailed();return 1;}

 wchar_t persistName[64]{};wsprintfW(persistName,L"Local\\MinecraftUI.Persist.%u",GetCurrentProcessId());
 HANDLE persistEvent=OpenEventW(SYNCHRONIZE,FALSE,persistName);
 if(persistEvent){persistent=true;CloseHandle(persistEvent);}
 session.Open(GetCurrentProcessId());runtime.Add(StartUI,FrameUI,StopUI);
 cleanupMessage=RegisterWindowMessageW(L"MinecraftUI.Cleanup.2D82B694-2B39-4482-8DB0-6CF3AD368A86");
 bool hooked=false;bool initialized=MH_Initialize()==MH_OK;
 if(initialized){
  HMODULE gdi=GetModuleHandleW(L"gdi32.dll");void* swap=gdi?(void*)GetProcAddress(gdi,"SwapBuffers"):nullptr;
  if(swap&&MH_CreateHook(swap,(void*)Render,(void**)&original)==MH_OK){
   if(Combat::InstallJniObserver())Log("LWJGL JNI observer enabled");
   hooked=MH_EnableHook(swap)==MH_OK;
  }
 }
 if(!hooked)stopping.store(true);
 else {ManualMap::MarkMapped();Log("Module loaded; overlay stays until the game exits");}
 while(!stopping.load()){

  if(!ManualMap::IsManual()&&!persistent){std::lock_guard<std::recursive_mutex> lock(guard);if(!session.Alive())stopping.store(true);}
  Sleep(20);
 }
 Log("Unload requested: waiting for client-thread cleanup");
 while(!cleanupDone.load()){
  HWND target=nullptr;
  {std::lock_guard<std::recursive_mutex> lock(guard);if(!everStarted)cleanupDone.store(true);else target=window;}
  if(target&&cleanupMessage)PostMessageW(target,cleanupMessage,0,0);
  Sleep(10);
 }

 Client::ShutdownWrites();
 if(initialized){
  while(MH_DisableHook(MH_ALL_HOOKS)!=MH_OK)Sleep(10);
  while(!ThreadsOutsideImage())Sleep(1);
  Sleep(50);
  while(!ThreadsOutsideImage())Sleep(1);
  if(MH_Uninitialize()!=MH_OK){Log("Hook release failed; module retained inactive");return 1;}
 }
 Log("Hooks removed and callbacks drained; unloading DLL");
 if(ManualMap::IsManual())ManualMap::DetachAndUnmap();
 FreeLibraryAndExitThread(selfModule,0);
}
}
extern "C" __declspec(dllexport) void MinecraftUI_RequestUnload(){
 CallbackLifetime::Lease callback;stopping.store(true,std::memory_order_release);
}
#ifdef MCUI_TEST_API
extern "C" __declspec(dllexport) void MinecraftUI_TestShowSettings(){
 CallbackLifetime::Lease callback;std::lock_guard<std::recursive_mutex> lock(guard);
 if(!stopping.load()){
  auto& app=Client::State();app.Option("language").value=1;app.Option("theme").value=6;app.Option("accent").value=std::array<float,4>{1,1,1,1};
  Menu::SetVisible(true);Menu::DebugOpen(7);
 }
}
#endif
BOOL APIENTRY DllMain(HMODULE module,DWORD reason,LPVOID reserved){
 if(reason==DLL_PROCESS_ATTACH){
  selfModule=module;

  auto info=(const ManualMap::MapInfo*)reserved;
  if(info){
   if(!ManualMap::Attach(info))return FALSE;
   selfBase=(uintptr_t)ManualMap::ImageBase();selfSize=ManualMap::ImageSize();
  }else{
   DisableThreadLibraryCalls(module);
   auto image=(const BYTE*)module;
   selfBase=(uintptr_t)module;selfSize=((const IMAGE_NT_HEADERS64*)(image+((const IMAGE_DOS_HEADER*)image)->e_lfanew))->OptionalHeader.SizeOfImage;
  }
  HANDLE t=CreateThread(nullptr,0,Start,nullptr,0,nullptr);if(t)CloseHandle(t);else return FALSE;}
 return TRUE;
}
