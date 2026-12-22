#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <gl/GL.h>
#include "overlay.h"

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821C
#endif
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK 0x9126
#endif
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126

namespace {
using CreateContext=HGLRC(WINAPI*)(HDC,HGLRC,const int*);
constexpr wchar_t kClassName[]=L"MinecraftUI.Overlay";

struct State {
 HWND hwnd=nullptr;HDC dc=nullptr;HGLRC ctx=nullptr;
 HWND game=nullptr;HDC gameDc=nullptr;HGLRC gameContext=nullptr;
 bool tried=false,shown=false,rendering=false,visible=false,broken=false;
 long left=0,top=0,width=0,height=0;
};
State state;
bool classRegistered=false;

bool CanShow(HWND game){
 return game&&IsWindow(game)&&!IsIconic(game)&&GetForegroundWindow()==game;
}

void Hide(){
 if(!state.shown||!state.hwnd)return;
 ShowWindow(state.hwnd,SW_HIDE);
 state.shown=false;
}

void Destroy(){
 HWND hwnd=state.hwnd;HDC dc=state.dc;HGLRC ctx=state.ctx;
 HDC gameDc=state.gameDc;HGLRC gameContext=state.gameContext;
 state=State{};
 if(ctx){
  if(wglGetCurrentContext()==ctx)wglMakeCurrent(gameDc,gameContext);
  wglDeleteContext(ctx);
 }
 if(dc&&hwnd)ReleaseDC(hwnd,dc);
 if(hwnd&&IsWindow(hwnd))DestroyWindow(hwnd);
 if(classRegistered){UnregisterClassW(kClassName,GetModuleHandleW(nullptr));classRegistered=false;}
}

LRESULT CALLBACK WindowProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
 if(msg==WM_NCHITTEST)return HTTRANSPARENT;
 if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
 if(msg==WM_CLOSE)return 0;
 return DefWindowProcW(hwnd,msg,wp,lp);
}

int PickPixelFormat(HDC dc){

 int count=DescribePixelFormat(dc,0,sizeof(PIXELFORMATDESCRIPTOR),nullptr);
 int best=0,score=-1;
 for(int index=1;index<=count;++index){
  PIXELFORMATDESCRIPTOR pfd{};pfd.nSize=sizeof(pfd);
  if(!DescribePixelFormat(dc,index,sizeof(pfd),&pfd))continue;
  if(!(pfd.dwFlags&PFD_DRAW_TO_WINDOW)||!(pfd.dwFlags&PFD_SUPPORT_OPENGL)||!(pfd.dwFlags&PFD_DOUBLEBUFFER))continue;
  if(pfd.iPixelType!=PFD_TYPE_RGBA||pfd.cColorBits<24||pfd.cAlphaBits<8)continue;
  int value=(pfd.cColorBits==32?4:0)+(pfd.cDepthBits>=24?2:0)+(pfd.cStencilBits>=8?1:0);
  if(value>score){score=value;best=index;}
 }
 return best;
}

bool RegisterClassOnce(){
 if(classRegistered)return true;
 WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);
 wc.style=CS_OWNDC;
 wc.lpfnWndProc=WindowProc;
 wc.hInstance=GetModuleHandleW(nullptr);
 wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
 wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);
 wc.lpszClassName=kClassName;

 if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
 classRegistered=true;
 return true;
}

bool Attach(HWND game,HDC gameDc,HGLRC gameContext){
 if(state.hwnd)return true;
 if(state.tried)return false;
 state.tried=true;
 if(!game||!IsWindow(game)||!gameDc||!gameContext||wglGetCurrentContext()!=gameContext)return false;

 auto create=reinterpret_cast<CreateContext>(wglGetProcAddress("wglCreateContextAttribsARB"));
 if(!create)return false;
 while(glGetError()!=GL_NO_ERROR){}
 int major=0,minor=0;
 glGetIntegerv(GL_MAJOR_VERSION,&major);
 glGetIntegerv(GL_MINOR_VERSION,&minor);
 if(glGetError()!=GL_NO_ERROR||major<3)return false;
 GLint profile=0;
 if(major>3||(major==3&&minor>=2))glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
 int attribs[16];int count=0;
 attribs[count++]=WGL_CONTEXT_MAJOR_VERSION_ARB;attribs[count++]=major;
 attribs[count++]=WGL_CONTEXT_MINOR_VERSION_ARB;attribs[count++]=minor;
 if(profile){attribs[count++]=WGL_CONTEXT_PROFILE_MASK_ARB;attribs[count++]=int(profile);}
 attribs[count]=0;
 RECT client{};POINT origin{};
 if(!GetClientRect(game,&client))return false;
 origin={client.left,client.top};
 if(!ClientToScreen(game,&origin))return false;
 int width=client.right-client.left,height=client.bottom-client.top;
 if(width<=0||height<=0)return false;
 if(!RegisterClassOnce())return false;

 HWND hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_LAYERED,kClassName,L"",WS_POPUP,origin.x,origin.y,width,height,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 if(!hwnd)return false;
 HDC dc=GetDC(hwnd);
 int format=dc?PickPixelFormat(dc):0;
 PIXELFORMATDESCRIPTOR pfd{};pfd.nSize=sizeof(pfd);
 if(!dc||!format||!DescribePixelFormat(dc,format,sizeof(pfd),&pfd)||!SetPixelFormat(dc,format,&pfd)){
  if(dc)ReleaseDC(hwnd,dc);
  DestroyWindow(hwnd);
  return false;
 }
 HGLRC ctx=create(dc,gameContext,attribs);
 if(!ctx){
  ReleaseDC(hwnd,dc);
  DestroyWindow(hwnd);
  return false;
 }
 HDC previousDc=wglGetCurrentDC();HGLRC previousCtx=wglGetCurrentContext();
 bool usable=wglMakeCurrent(dc,ctx)&&glGetString(GL_VERSION)!=nullptr;
 wglMakeCurrent(previousDc,previousCtx);
 if(!usable){
  wglDeleteContext(ctx);
  ReleaseDC(hwnd,dc);
  DestroyWindow(hwnd);
  return false;
 }

 HRGN region=CreateRectRgn(0,0,-1,-1);
 DWM_BLURBEHIND blur{};blur.dwFlags=DWM_BB_ENABLE|DWM_BB_BLURREGION;blur.fEnable=TRUE;blur.hRgnBlur=region;
 HRESULT blurred=region?DwmEnableBlurBehindWindow(hwnd,&blur):E_OUTOFMEMORY;
 if(region)DeleteObject(region);
 if(FAILED(blurred)||!SetLayeredWindowAttributes(hwnd,0,255,LWA_ALPHA)||
    !SetWindowDisplayAffinity(hwnd,WDA_EXCLUDEFROMCAPTURE)){
  wglDeleteContext(ctx);
  ReleaseDC(hwnd,dc);
  DestroyWindow(hwnd);
  return false;
 }
 state.hwnd=hwnd;state.dc=dc;state.ctx=ctx;
 state.game=game;state.gameDc=gameDc;state.gameContext=gameContext;
 state.left=origin.x;state.top=origin.y;state.width=width;state.height=height;
 return true;
}
}

namespace Overlay {
bool Prepare(HDC dc,HWND game,bool wanted){
 if(!wanted||state.broken){state.visible=false;Hide();return false;}
 if(!state.hwnd){
  if(!state.tried)Attach(game,dc,wglGetCurrentContext());
  if(!state.hwnd)return false;
 }

 if(game!=state.game||dc!=state.gameDc||wglGetCurrentContext()!=state.gameContext||!CanShow(game)){
  state.visible=false;Hide();return false;
 }
 RECT client{};
 if(!GetClientRect(game,&client)){state.visible=false;Hide();return false;}
 POINT origin={client.left,client.top};
 if(!ClientToScreen(game,&origin)){state.visible=false;Hide();return false;}
 int width=client.right-client.left,height=client.bottom-client.top;
 if(width<=0||height<=0){state.visible=false;Hide();return false;}
 if(origin.x!=state.left||origin.y!=state.top||width!=state.width||height!=state.height){
  state.left=origin.x;state.top=origin.y;state.width=width;state.height=height;
  SetWindowPos(state.hwnd,HWND_TOPMOST,origin.x,origin.y,width,height,SWP_NOACTIVATE|SWP_NOOWNERZORDER);
 }
 state.visible=true;
 return true;
}

bool Begin(){
 state.rendering=false;
 if(!state.ctx||!state.dc)return false;
 if(!wglMakeCurrent(state.dc,state.ctx)){
  state.broken=true;state.visible=false;Hide();
  return false;
 }
 state.rendering=true;
 glDisable(GL_SCISSOR_TEST);
 glDisable(GL_DEPTH_TEST);
 glDisable(GL_BLEND);
 glClearColor(0.f,0.f,0.f,0.f);
 glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
 return true;
}

void Present(){
 if(!state.rendering)return;
 SwapBuffers(state.dc);

 if(state.visible&&!state.shown){
  ShowWindow(state.hwnd,SW_SHOWNOACTIVATE);
  state.shown=true;
 }
}

void End(){
 if(!state.rendering)return;
 state.rendering=false;
 wglMakeCurrent(state.gameDc,state.gameContext);
}

void Suspend(){state.visible=false;Hide();}

bool Failed(){return state.tried&&(!state.hwnd||state.broken);}

bool IsOwnDc(HDC dc){return state.dc&&dc==state.dc;}

void Shutdown(){
 state.visible=false;
 Hide();
 if(!state.hwnd)return;
 Destroy();
}
}
