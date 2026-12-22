
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <wincodec.h>
#define IMGUI_DEFINE_MATH_OPERATORS
#include "menu.h"
#include "client.h"
#include "menu_widgets.h"
#include "menu_icons.h"
#include "menu_fonts.h"
#include "profile_assets.h"
#include "hat_assets.h"
#include "profile_shaders.h"
#include "mc_assets.h"
#include "imgui_internal.h"
#include "json.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <intrin.h>

namespace {
using json=nlohmann::json;
using namespace MenuUi;

constexpr float MainW=990.f,MainH=800.f,ContentX=16.f,ContentY=76.f,ContentW=958.f,ContentH=661.f,ColumnGap=14.f;
constexpr float FitW=1030.f,FitH=840.f;
constexpr float DefaultMenuX=20.f,DefaultMenuY=20.f;
constexpr float CardChrome=93.f,CardBottom=14.f;
constexpr const char* ClientVersion="v1.0.0";
constexpr int TabCount=5;
enum TabIndex { TabCombat=0,TabVisuals=1,TabMisc=2,TabConfigs=3,TabProfile=4 };
const char* const tabNames[TabCount]={"Бой","Визуал","Разное","Конфиги","Профиль"};
const int tabIcons[TabCount]={IconAperture,IconPerson,IconGrid,IconFileClock,IconSettings};

std::unique_ptr<ImTextureData> activeAvatarTex,activeBannerTex;
std::vector<std::unique_ptr<ImTextureData>> retiredTextures;
ImTextureData steveTex,armorTex,logoTex,hatTex[4];
bool texturesRegistered=false;
std::unordered_map<ImGuiID,float> scrollTargets;
float previewYaw=0.45f,previewPitch=-0.15f;
char nickEditBuf[64]{};

void RegisterTexture(ImTextureData& tex,const unsigned char* rgba,int w,int h){
 tex.DestroyPixels();
 tex.Create(ImTextureFormat_RGBA32,w,h);
 std::memcpy(tex.GetPixels(),rgba,(size_t)w*h*4);
 tex.UseColors=true;
 tex.SetStatus(ImTextureStatus_WantCreate);
 ImGui::RegisterUserTexture(&tex);
}

void PruneRetiredTextures(){
 retiredTextures.erase(std::remove_if(retiredTextures.begin(),retiredTextures.end(),[](const auto& p){
  return !p||p->Status==ImTextureStatus_Destroyed;
 }),retiredTextures.end());
}

void ReplaceProfileTexture(std::unique_ptr<ImTextureData>& slot,const unsigned char* rgba,int w,int h){
 PruneRetiredTextures();
 if(slot){
  if(slot->Status!=ImTextureStatus_Destroyed)slot->SetStatus(ImTextureStatus_WantDestroy);
  retiredTextures.push_back(std::move(slot));
 }
 slot=std::make_unique<ImTextureData>();
 RegisterTexture(*slot,rgba,w,h);
}

bool LoadImageFileWic(const std::wstring& path,std::vector<unsigned char>& rgba,int& outW,int& outH,int maxDim){
 bool comInit=SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED));
 IWICImagingFactory* factory=nullptr;
 IWICBitmapDecoder* decoder=nullptr;
 IWICBitmapFrameDecode* frame=nullptr;
 IWICBitmapScaler* scaler=nullptr;
 IWICFormatConverter* conv=nullptr;
 bool ok=false;
 if(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&
    SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder))&&
    SUCCEEDED(decoder->GetFrame(0,&frame))){
  UINT w=0,h=0;
  if(SUCCEEDED(frame->GetSize(&w,&h))&&w>0&&h>0){
   IWICBitmapSource* src=frame;
   if((int)w>maxDim||(int)h>maxDim){
    double s=std::min((double)maxDim/w,(double)maxDim/h);
    UINT nw=std::max<UINT>(1,(UINT)(w*s)),nh=std::max<UINT>(1,(UINT)(h*s));
    if(SUCCEEDED(factory->CreateBitmapScaler(&scaler))&&SUCCEEDED(scaler->Initialize(frame,nw,nh,WICBitmapInterpolationModeFant))){
     src=scaler;w=nw;h=nh;
    }
   }
   if(SUCCEEDED(factory->CreateFormatConverter(&conv))&&
      SUCCEEDED(conv->Initialize(src,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0.0,WICBitmapPaletteTypeCustom))){
    rgba.resize((size_t)w*h*4);
    if(SUCCEEDED(conv->CopyPixels(nullptr,w*4,(UINT)rgba.size(),rgba.data()))){
     outW=(int)w;outH=(int)h;ok=true;
    }
   }
  }
 }
 if(conv)conv->Release();
 if(scaler)scaler->Release();
 if(frame)frame->Release();
 if(decoder)decoder->Release();
 if(factory)factory->Release();
 if(comInit)CoUninitialize();
 return ok;
}

std::wstring WidenUtf8(const std::string& s){
 if(s.empty())return {};
 int n=MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0);
 std::wstring out(n,L'\0');
 if(n)MultiByteToWideChar(CP_UTF8,0,s.data(),(int)s.size(),out.data(),n);
 return out;
}

std::string NarrowUtf8(const std::wstring& s){
 if(s.empty())return {};
 int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr);
 std::string out(n,'\0');
 if(n)WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),out.data(),n,nullptr,nullptr);
 return out;
}

void Notify(const std::string& text);
void ApplyProfileImageFromPath(bool isAvatar,const std::wstring& srcPath){
 std::vector<unsigned char> rgba;int w=0,h=0;
 if(!LoadImageFileWic(srcPath,rgba,w,h,isAvatar?512:1024)){
  Notify("Не удалось загрузить изображение");return;
 }
 ReplaceProfileTexture(isAvatar?activeAvatarTex:activeBannerTex,rgba.data(),w,h);
}

void PickAndApplyProfileImage(bool isAvatar){
 wchar_t fileBuf[MAX_PATH]{};
 OPENFILENAMEW ofn{};
 ofn.lStructSize=sizeof(ofn);
 ofn.hwndOwner=GetActiveWindow();
 ofn.lpstrFilter=L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0";
 ofn.lpstrFile=fileBuf;
 ofn.nMaxFile=MAX_PATH;
 ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
 if(!GetOpenFileNameW(&ofn))return;
 std::error_code ec;
 std::filesystem::path dir=Client::State().Folder()/L"profile";
 std::filesystem::create_directories(dir,ec);
 std::filesystem::path dst=dir/(isAvatar?L"avatar.img":L"banner.img");
 std::filesystem::copy_file(fileBuf,dst,std::filesystem::copy_options::overwrite_existing,ec);
 std::wstring usePath=ec?std::wstring(fileBuf):dst.wstring();
 ApplyProfileImageFromPath(isAvatar,usePath);
 Client::App& app=Client::State();
 app.Option(isAvatar?"profile_avatar":"profile_banner").value=NarrowUtf8(usePath);
 app.Changed();
}

void InitProfileTextures(){
 if(texturesRegistered)return;
 ReplaceProfileTexture(activeAvatarTex,ProfileAssets::AvatarRgba,ProfileAssets::AvatarW,ProfileAssets::AvatarH);
 ReplaceProfileTexture(activeBannerTex,ProfileAssets::BannerRgba,ProfileAssets::BannerW,ProfileAssets::BannerH);
 RegisterTexture(steveTex,McAssets::SteveRgba,McAssets::SteveW,McAssets::SteveH);
 RegisterTexture(armorTex,McAssets::ArmorAtlasRgba,McAssets::ArmorAtlasW,McAssets::ArmorAtlasH);
 RegisterTexture(logoTex,ProfileAssets::LogoRgba,ProfileAssets::LogoW,ProfileAssets::LogoH);
 RegisterTexture(hatTex[0],HatAssets::SantaRgba,HatAssets::Size,HatAssets::Size);
 RegisterTexture(hatTex[1],HatAssets::CatEarsRgba,HatAssets::Size,HatAssets::Size);
 RegisterTexture(hatTex[2],HatAssets::CrownRgba,HatAssets::Size,HatAssets::Size);
 RegisterTexture(hatTex[3],HatAssets::BoykisserRgba,HatAssets::Size,HatAssets::Size);
 MenuUi::SetMcTextures(&steveTex,&armorTex);
 texturesRegistered=true;
}

void ShutdownProfileTextures(){
 if(!texturesRegistered)return;
 MenuUi::SetMcTextures(nullptr,nullptr);
 if(activeAvatarTex){
  if(activeAvatarTex->Status!=ImTextureStatus_Destroyed)activeAvatarTex->SetStatus(ImTextureStatus_WantDestroy);
  retiredTextures.push_back(std::move(activeAvatarTex));
 }
 if(activeBannerTex){
  if(activeBannerTex->Status!=ImTextureStatus_Destroyed)activeBannerTex->SetStatus(ImTextureStatus_WantDestroy);
  retiredTextures.push_back(std::move(activeBannerTex));
 }
 retiredTextures.clear();
 if(steveTex.Status!=ImTextureStatus_Destroyed)steveTex.SetStatus(ImTextureStatus_WantDestroy);
 if(armorTex.Status!=ImTextureStatus_Destroyed)armorTex.SetStatus(ImTextureStatus_WantDestroy);
 if(logoTex.Status!=ImTextureStatus_Destroyed)logoTex.SetStatus(ImTextureStatus_WantDestroy);
 for(auto& ht:hatTex)if(ht.Status!=ImTextureStatus_Destroyed)ht.SetStatus(ImTextureStatus_WantDestroy);
 texturesRegistered=false;
}

bool visible=true,safe=false,screenOpen=false;
void (*unhookHandler)()=nullptr;
int tab=TabCombat,visualSection=0,miscSection=0;
bool layoutDirty=false;
ImVec2 menuPosition(DefaultMenuX,DefaultMenuY);
bool hasPendingLayout=false;
ImVec2 pendingMenu(DefaultMenuX,DefaultMenuY);
float previewScale=0.f;
std::string profileName,friendName,message;
float messageTime=0;
int* capture=nullptr;
float navWeights[TabCount]{};
bool navInit=false;
struct Transition {int key=-1;float elapsed=0,opacity=1,offset=0,duration=0;};
Transition contentMotion;
float contentOpacity=1,contentOffset=0;
bool searchOpen=false,searchFocus=false,searchJustOpened=false,searchHovered=false;
int searchSelected=0;
char searchQuery[96]{};
std::string searchLastQuery;
struct SearchEntry {std::string id,label,meta,haystack;int tab=0,section=0;};
std::vector<SearchEntry> searchIndex;
std::vector<int> searchResults;
float samples[120]{};int sampleIndex=0;
std::vector<std::string> keybindLines;double keybindBuilt=-1;

std::string Lower(std::string value){
 for(size_t i=0;i<value.size();++i){
  unsigned char c=(unsigned char)value[i];
  if(c==0xD0&&i+1<value.size()){
   unsigned char n=(unsigned char)value[i+1];
   if(n>=0x90&&n<=0x9F){value[i]=(char)0xD0;value[i+1]=(char)(n+0x20);++i;continue;}
   if(n>=0xA0&&n<=0xAF){value[i]=(char)0xD1;value[i+1]=(char)(n-0x20);++i;continue;}
   if(n==0x81){value[i]=(char)0xD1;value[i+1]=(char)0x91;++i;continue;}
  }
  if(c<128)value[i]=(char)std::tolower(c);
 }
 return value;
}
std::string Narrow(const wchar_t* text){
 if(!text)return {};
 int size=WideCharToMultiByte(CP_UTF8,0,text,-1,nullptr,0,nullptr,nullptr);
 if(size<=1)return {};
 std::string result((size_t)size-1,'\0');
 WideCharToMultiByte(CP_UTF8,0,text,-1,result.data(),size,nullptr,nullptr);
 return result;
}
constexpr int kKeyWheelUp=1001;
constexpr int kKeyWheelDown=1002;
bool IsMouseBindKey(int key){
 return key==ImGuiKey_MouseMiddle||key==ImGuiKey_MouseX1||key==ImGuiKey_MouseX2||key==kKeyWheelUp||key==kKeyWheelDown;
}
bool IsBindableKey(int key){
 return (key>=ImGuiKey_Keyboard_BEGIN&&key<ImGuiKey_Keyboard_END&&key!=ImGuiKey_RightAlt)||IsMouseBindKey(key);
}
bool IsBindPressed(int key){
 if(key==kKeyWheelUp)return ImGui::GetIO().MouseWheel>0.f;
 if(key==kKeyWheelDown)return ImGui::GetIO().MouseWheel<0.f;
 return IsBindableKey(key)&&ImGui::IsKeyPressed((ImGuiKey)key,false);
}
std::string KeyName(int key){
 if(!key)return "-";
 if(key==kKeyWheelUp)return "Wheel Up";
 if(key==kKeyWheelDown)return "Wheel Down";
 const char* name=ImGui::GetKeyName((ImGuiKey)key);
 return name&&*name?name:"Key "+std::to_string(key);
}
ImVec2 ClampPoint(ImVec2 pos,ImVec2 size){
 ImVec2 view=ImGui::GetIO().DisplaySize;
 return ImVec2(ImClamp(pos.x,0.f,ImMax(0.f,view.x-size.x)),ImClamp(pos.y,0.f,ImMax(0.f,view.y-size.y)));
}
void Notify(const std::string& text){message=text;messageTime=(float)ImGui::GetTime();}
void LabelCentered(ImVec2 center,const char* text,ImU32 color,float size){
 ImVec2 extent=TextSize(text,size);
 Label(ImVec2(center.x-extent.x*.5f,center.y-extent.y*.5f),text,color,size);
}
void Keycap(ImVec2 p,ImVec2 size,const char* caption){
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),Raised,5);
 ImGui::GetWindowDrawList()->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),Line,S(5),0,S(1));
 LabelCentered(ImVec2(p.x+size.x*.5f,p.y+size.y*.5f),caption,Muted,12);
}

struct SystemInfo {std::string cpu,gpu,user;unsigned long long ram=0;};
const SystemInfo& Info(){
 static const SystemInfo info=[]{
  SystemInfo result;
  int regs[4]{};char brand[49]{};
  __cpuid(regs,0x80000000);
  if((unsigned)regs[0]>=0x80000004){
   for(int i=0;i<3;++i){__cpuid(regs,0x80000002+i);std::memcpy(brand+i*16,regs,16);}
   std::string text=brand;
   size_t first=text.find_first_not_of(' ');
   if(first!=std::string::npos)text.erase(0,first);
   while(!text.empty()&&text.back()==' ')text.pop_back();
   result.cpu=text;
  }
  if(result.cpu.empty())result.cpu="Unknown CPU";
  MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
  if(GlobalMemoryStatusEx(&memory))result.ram=memory.ullTotalPhys;
  wchar_t gpu[512]{};DWORD bytes=sizeof(gpu);
  if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\0000",L"DriverDesc",RRF_RT_REG_SZ,nullptr,gpu,&bytes)==ERROR_SUCCESS)result.gpu=Narrow(gpu);
  if(result.gpu.empty())result.gpu="Unknown GPU";
  wchar_t user[256]{};DWORD length=sizeof(user);
  if(GetEnvironmentVariableW(L"USERNAME",user,length)>0)result.user=Narrow(user);
  if(result.user.empty())result.user="Player";
  return result;
 }();
 return info;
}

void SaveLayout(){
 if(!layoutDirty)return;
 try {
  std::filesystem::path folder=Client::State().Folder()/L"ui";
  std::filesystem::create_directories(folder);
  float s=MenuUi::Scale>1e-3f?MenuUi::Scale:1.f;
  json data;data["version"]=2;
  data["menu"]={menuPosition.x/s,menuPosition.y/s};
  std::ofstream file(folder/L"layout.json",std::ios::binary|std::ios::trunc);
  file<<data.dump(2);
  if(file)layoutDirty=false;
 }catch(const std::exception& error){Notify(std::string("Не удалось сохранить расположение: ")+error.what());}
}
bool LoadLayout(){
 try {
  std::ifstream file(Client::State().Folder()/L"ui"/L"layout.json");
  if(!file)return false;
  json data;file>>data;
  if(!data.contains("menu")||!data["menu"].is_array()||data["menu"].size()!=2)return false;
  if(!data["menu"][0].is_number()||!data["menu"][1].is_number())return false;
  float x=data["menu"][0].get<float>(),y=data["menu"][1].get<float>();
  if(!std::isfinite(x)||!std::isfinite(y))return false;
  pendingMenu=ImVec2(x,y);
  return true;
 }catch(...){return false;}
}

void Style(){
 Client::App& app=Client::State();
 ImGuiStyle& style=ImGui::GetStyle();
 style.WindowRounding=S(24);style.WindowBorderSize=0;style.FrameRounding=S(7);style.FramePadding=ImVec2(S(10),S(7));
 style.ScrollbarSize=S(4);style.GrabRounding=S(8);style.GrabMinSize=S(8);style.ItemSpacing=ImVec2(S(8),S(6));
 style.PopupRounding=S(10);style.PopupBorderSize=1;style.ChildBorderSize=0;style.WindowPadding=ImVec2(S(8),S(8));
 ImVec4 accent=ImGui::ColorConvertU32ToFloat4(Accent);
 auto panelC=std::get<std::array<float,4>>(app.Option("panel_color").value);
 auto borderC=std::get<std::array<float,4>>(app.Option("border_color").value);
 int guiStyle=std::get<Client::Choice>(app.Option("gui_style").value).selected;
 float guiOp=std::clamp(std::get<float>(app.Option("gui_opacity").value),0.35f,1.f);
 float winAlpha=(guiStyle==0)?guiOp:((guiStyle==1)?guiOp*0.90f:0.f);
 float cardAlpha=(guiStyle==0)?guiOp:((guiStyle==1)?guiOp*0.86f:guiOp*0.48f);
 MenuUi::SetThemeColors(panelC,borderC,cardAlpha);
 style.Colors[ImGuiCol_Text]=ImGui::ColorConvertU32ToFloat4(Text);
 style.Colors[ImGuiCol_TextDisabled]=ImGui::ColorConvertU32ToFloat4(Muted);
 style.Colors[ImGuiCol_WindowBg]=ImVec4(panelC[0],panelC[1],panelC[2],winAlpha);
 style.Colors[ImGuiCol_ChildBg]=ImVec4(0,0,0,0);
 style.Colors[ImGuiCol_PopupBg]=ImVec4(panelC[0],panelC[1],panelC[2],.98f);
 style.Colors[ImGuiCol_Border]=ImVec4(borderC[0],borderC[1],borderC[2],borderC[3]);
 style.Colors[ImGuiCol_Border]=ImGui::ColorConvertU32ToFloat4(Line);
 style.Colors[ImGuiCol_FrameBg]=ImGui::ColorConvertU32ToFloat4(Base);
 style.Colors[ImGuiCol_FrameBgHovered]=ImGui::ColorConvertU32ToFloat4(Raised);
 style.Colors[ImGuiCol_FrameBgActive]=ImGui::ColorConvertU32ToFloat4(Raised);
 style.Colors[ImGuiCol_Button]=accent;
 style.Colors[ImGuiCol_ButtonHovered]=ImGui::ColorConvertU32ToFloat4(AccentBright);
 style.Colors[ImGuiCol_ButtonActive]=ImGui::ColorConvertU32ToFloat4(AccentEdge);
 style.Colors[ImGuiCol_Header]=ImGui::ColorConvertU32ToFloat4(Raised);
 style.Colors[ImGuiCol_HeaderHovered]=ImGui::ColorConvertU32ToFloat4(Mix(Raised,Accent,.25f));
 style.Colors[ImGuiCol_HeaderActive]=ImGui::ColorConvertU32ToFloat4(Mix(Raised,Accent,.4f));
 style.Colors[ImGuiCol_CheckMark]=accent;
 style.Colors[ImGuiCol_TextSelectedBg]=ImVec4(accent.x,accent.y,accent.z,.35f);
 style.Colors[ImGuiCol_ScrollbarBg]=ImVec4(0,0,0,0);
 style.Colors[ImGuiCol_ScrollbarGrab]=ImVec4(.45f,.45f,.5f,.5f);
 style.Colors[ImGuiCol_ScrollbarGrabHovered]=ImVec4(.6f,.6f,.65f,.8f);
 style.Colors[ImGuiCol_ScrollbarGrabActive]=ImVec4(.7f,.7f,.75f,1.f);
 style.Colors[ImGuiCol_Separator]=ImGui::ColorConvertU32ToFloat4(Line);
}

void AdvanceTransition(Transition& motion,int key,float deltaSeconds,float duration){
 duration=std::clamp(duration,.01f,.25f);
 if(motion.key<0){motion.key=key;motion.elapsed=duration;}
 else if(motion.key!=key){motion.key=key;motion.elapsed=0;}
 else if(motion.elapsed>=motion.duration)motion.elapsed=duration;
 else motion.elapsed=std::min(duration,motion.elapsed+std::clamp(deltaSeconds,0.f,.1f));
 motion.duration=duration;
 float t=motion.elapsed/duration;
 motion.opacity=t*t*(3.f-2.f*t);
 motion.offset=12.f*(1.f-std::pow(1.f-t,3.f));
}

template<class T> T& Value(Client::Module& module,const char* id){return std::get<T>(module.Get(id).value);}
bool Bool(Client::Module& module,const char* id){return Value<bool>(module,id);}

void HudPanel(Client::Module& module,const char* suffix,const char* xId,const char* yId,const std::vector<std::string>& lines,bool graph){
 ImVec2 display=ImGui::GetIO().DisplaySize;
 float fontScale=Value<float>(module,"scale"),fs=14.f*fontScale;
 float width=S(96),height=S(16+18*(float)lines.size()+(graph?48:0));
 for(const auto& line:lines)width=ImMax(width,TextSize(line.c_str(),fs).x+S(20));
 ImVec2 size(ImMin(width,display.x),ImMin(height,display.y));
 auto& x=Value<float>(module,xId);auto& y=Value<float>(module,yId);
 ImVec2 p=ClampPoint(ImVec2(display.x*x*.01f,display.y*y*.01f),size);
 if(visible&&(x!=p.x/display.x*100||y!=p.y/display.y*100)){x=p.x/display.x*100;y=p.y/display.y*100;Client::State().Changed();}
 ImGui::SetNextWindowPos(p,ImGuiCond_Always);ImGui::SetNextWindowSize(size,ImGuiCond_Always);
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
 int flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoBringToFrontOnFocus;
 if(!visible)flags|=ImGuiWindowFlags_NoInputs;
 ImGui::Begin((std::string("##hud_hud")+suffix).c_str(),nullptr,flags);
 ImGui::PopStyleVar();

 if(visible)ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
 ImDrawList* draw=ImGui::GetWindowDrawList();
 float opacity=Value<float>(module,"background");
 draw->AddRectFilled(p,p+size,IM_COL32(15,15,15,(int)(opacity*255)),S(7));
 draw->AddRect(p,p+size,Line,S(7));
 std::array<float,4> color=Value<std::array<float,4>>(module,"color");
 ImU32 textColor=ImGui::ColorConvertFloat4ToU32(ImVec4(color[0],color[1],color[2],color[3]));
 ImFont* font=FontFor(fs);
 for(size_t i=0;i<lines.size();++i){
  ImVec2 at(p.x+S(10),p.y+S(8+18*(float)i));
  draw->PushClipRect(at,ImVec2(p.x+size.x-S(10),at.y+S(fs+5)),true);
  draw->AddText(font,S(fs),at,textColor,lines[i].c_str());
  draw->PopClipRect();
 }
 if(graph){
  ImVec2 a(p.x+S(8),p.y+size.y-S(43));
  for(int i=1;i<120;++i){
   float previous=samples[(sampleIndex+i-1)%120],next=samples[(sampleIndex+i)%120];
   draw->AddLine(ImVec2(a.x+(size.x-S(16))*(i-1)/119.f,a.y+S(36)*(1-ImClamp(previous/50.f,0.f,1.f))),
                 ImVec2(a.x+(size.x-S(16))*i/119.f,a.y+S(36)*(1-ImClamp(next/50.f,0.f,1.f))),Accent,S(1));
  }
 }
 if(visible){
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##drag",size);
  if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0)){
   p=ClampPoint(ImVec2(p.x+ImGui::GetIO().MouseDelta.x,p.y+ImGui::GetIO().MouseDelta.y),size);
   x=p.x/display.x*100;y=p.y/display.y*100;Client::State().Changed();
  }
 }
 ImGui::End();
}

void Hud(){
 Client::App& app=Client::State();
 Client::Module& wm=app.Get("watermark");
 if(wm.running){
  if(wm.onFrame)wm.onFrame();
  else{
   Client::MultiBoolean& elements=Value<Client::MultiBoolean>(wm,"elements");
   std::vector<std::string> lines;
   if(elements.Enabled("watermark"))lines.push_back(Value<std::string>(wm,"label")+" | RALT");
   if(elements.Enabled("clock")){
    std::time_t now=std::time(nullptr);std::tm tm{};localtime_s(&tm,&now);
    char text[64];bool seconds=Value<bool>(wm,"seconds"),format24=Value<bool>(wm,"format24");
    std::strftime(text,sizeof(text),format24?(seconds?"%H:%M:%S":"%H:%M"):(seconds?"%I:%M:%S %p":"%I:%M %p"),&tm);
    lines.push_back(Value<std::string>(wm,"prefix")+text);
   }
   if(elements.Enabled("fps")){char text[32];std::snprintf(text,sizeof(text),"%.0f FPS",ImGui::GetIO().Framerate);lines.emplace_back(text);}
   if(elements.Enabled("frame_time")){char text[32];std::snprintf(text,sizeof(text),"%.2f ms",ImGui::GetIO().DeltaTime*1000);lines.emplace_back(text);}
   if(!lines.empty()||elements.Enabled("graph"))HudPanel(wm,"","x","y",lines,elements.Enabled("graph"));
  }
 }
 Client::Module& kb=app.Get("keybinds");
 if(kb.running){
  if(kb.onFrame)kb.onFrame();
  else{
   std::vector<std::string>& keys=keybindLines;
   if(ImGui::GetTime()-keybindBuilt>0.25){
    keys.assign(1,"Keybinds");
    for(auto& entry:app.modules){
     if(Client::HiddenFromGui(entry))continue;
     if(entry.bind)keys.push_back(entry.label+" ["+KeyName(entry.bind)+"] "+(entry.enabled?"ON":"OFF"));
     if(entry.id=="key_pearl"||entry.id=="key_winds"){
      int key=std::get<int>(entry.Get("activateKey").value);
      if(key)keys.push_back(std::string(entry.id=="key_pearl"?"Pearl [":"Winds [")+KeyName(key)+"]");
     }
    }
    if(keys.size()==1)keys.push_back("No binds yet");
    keybindBuilt=ImGui::GetTime();
   }
   HudPanel(kb,"_keys","keys_x","keys_y",keys,false);
  }
 }
}

bool CaptureTargetValid(){
 Client::App& app=Client::State();
 for(auto& module:app.modules){
  if(Client::HiddenFromGui(module))continue;
  if(capture==&module.bind)return true;
  for(auto& setting:module.settings)
   if(setting.id=="activateKey"&&capture==std::get_if<int>(&setting.value))return true;
 }
 return false;
}
void PollBinding(){
 if(!capture)return;
 Client::App& app=Client::State();
 if(!CaptureTargetValid()){capture=nullptr;return;}
 float wheel=ImGui::GetIO().MouseWheel;
 if(wheel>0.f){*capture=kKeyWheelUp;capture=nullptr;app.Changed();return;}
 if(wheel<0.f){*capture=kKeyWheelDown;capture=nullptr;app.Changed();return;}
 for(int key:{(int)ImGuiKey_MouseMiddle,(int)ImGuiKey_MouseX1,(int)ImGuiKey_MouseX2}){
  if(ImGui::IsKeyPressed((ImGuiKey)key,false)){
   *capture=key;capture=nullptr;app.Changed();return;
  }
 }
 for(int key=ImGuiKey_Keyboard_BEGIN;key<ImGuiKey_Keyboard_END;++key){
  if(key==ImGuiKey_RightAlt)continue;
  if(ImGui::IsKeyPressed((ImGuiKey)key,false)){
   *capture=key==ImGuiKey_Escape?0:key;
   capture=nullptr;
   app.Changed();
   return;
  }
 }
}
 void CloseSearch();
void Hotkeys(){
  if(screenOpen){visible=false;capture=nullptr;CloseSearch();return;}
  bool capturing=capture!=nullptr;
 PollBinding();
 if(capturing)return;
 if(ImGui::IsKeyPressed(ImGuiKey_RightAlt,false)){
  if(safe)safe=false;
  visible=!visible;
  if(!visible){capture=nullptr;searchOpen=false;}
  return;
 }
 if(visible||safe||ImGui::GetIO().WantTextInput)return;
 Client::App& app=Client::State();
 for(auto& module:app.modules){
  if(Client::HiddenFromGui(module))continue;
  if(IsBindPressed(module.bind))app.SetEnabled(module,!module.enabled);
  if((module.id=="key_pearl"||module.id=="key_winds")&&module.running){
   int key=std::get<int>(module.Get("activateKey").value);
   if(IsBindPressed(key))module.actionRequested=true;
  }
 }
}

template<class Body> void ContentArea(const char* id,float x,float y,float w,float h,bool scrollbar,Body&& body){
 ImGui::SetCursorPos(ImVec2(S(x),S(y+contentOffset)));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
 ImGuiWindowFlags flags=ImGuiWindowFlags_NoBackground;
 if(scrollbar)flags|=ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse;
 if(ImGui::BeginChild(id,ImVec2(S(w),S(h-contentOffset)),ImGuiChildFlags_None,flags)){
  if(scrollbar){
   ImGuiID childId=ImGui::GetCurrentWindow()->ID;
   float maxScroll=ImGui::GetScrollMaxY();
   float currentScroll=ImGui::GetScrollY();
   auto it=scrollTargets.find(childId);
   if(it==scrollTargets.end())it=scrollTargets.emplace(childId,currentScroll).first;

   if(ImGui::IsMouseDown(0)&&!ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)){
    it->second=currentScroll;
   }
   if(ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows|ImGuiHoveredFlags_AllowWhenBlockedByPopup)){
    float wheel=ImGui::GetIO().MouseWheel;
    if(wheel!=0.f)it->second-=wheel*S(72.f);
   }
   it->second=std::clamp(it->second,0.f,maxScroll);
   float dt=std::clamp(ImGui::GetIO().DeltaTime,0.f,.1f);
   float nextScroll=currentScroll+(it->second-currentScroll)*(1.f-std::exp(-dt/.055f));
   if(std::abs(it->second-nextScroll)<.25f)nextScroll=it->second;
   ImGui::SetScrollY(nextScroll);
  }
  ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha,1.f);
  ImGui::BeginDisabled(contentOpacity<.95f);
  body();
  ImGui::EndDisabled();
  ImGui::PopStyleVar();
 }
 ImGui::EndChild();
 ImGui::PopStyleVar();
}

template<class Body> void Card(const char* id,float width,const char* title,const char* subtitle,float height,Body&& body){
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(14));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(16)));
 if(ImGui::BeginChild(id,ImVec2(S(width),S(height)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 wp=ImGui::GetWindowPos(),ws=ImGui::GetWindowSize();
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  ImDrawList* draw=ImGui::GetWindowDrawList();
  draw->AddRect(wp,ImVec2(wp.x+ws.x,wp.y+ws.y),Line,S(14),0,S(1));
  if(title&&*title){
   LabelClipped(p,title,White,22,w);
   LabelClipped(ImVec2(p.x,p.y+S(25)),subtitle,Muted,16,w);
   draw->AddLine(ImVec2(p.x-S(16),p.y+S(56)),ImVec2(p.x+w+S(16),p.y+S(56)),Line,S(1));
   ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(75)));
  }
  body();
  ImGui::Dummy(ImVec2(0,0));
  FadeWindow(draw,contentOpacity);
 }
 ImGui::EndChild();
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();
}

float ModuleCardHeight(const Client::Module& module){
 float body=RowBind;
 for(const auto& setting:module.settings)body+=SettingRowHeight(setting);
 return CardChrome+body-RowGap+CardBottom;
}

void ModuleCard(Client::Module& module,float width,float minHeight=0){
 Client::App& app=Client::State();
 float height=ImMax(ModuleCardHeight(module),minHeight);
 ImGui::PushID(module.id.c_str());
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(14));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(16)));
 SetScope(module.id.c_str());
 if(ImGui::BeginChild("card",ImVec2(S(width),S(height)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 windowPos=ImGui::GetWindowPos(),windowSize=ImGui::GetWindowSize();
  Remember("card",windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y));
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  ImDrawList* draw=ImGui::GetWindowDrawList();
  draw->AddRect(windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y),Line,S(14),0,S(1));
  LabelClipped(p,module.label.c_str(),White,22,ImMax(1.f,w-S(48)));
  bool enabled=module.enabled;
  if(ToggleAt("##enabled",enabled,ImVec2(p.x+w-S(40),p.y+S(2)),"toggle"))app.SetEnabled(module,enabled);
  LabelClipped(ImVec2(p.x,p.y+S(25)),module.description.c_str(),Muted,16,w);
  draw->AddLine(ImVec2(p.x-S(16),p.y+S(56)),ImVec2(p.x+w+S(16),p.y+S(56)),Line,S(1));
  ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(75)));
  if(BindRow("bind","Клавиша модуля",module.bind,capture))app.Changed();
  for(auto& setting:module.settings)if(SettingRow(setting,capture))app.Changed();
  ImGui::Dummy(ImVec2(0,0));
  FadeWindow(draw,contentOpacity);
 }
 ImGui::EndChild();
 SetScope("");
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();ImGui::PopID();
}

bool InCategories(const Client::Module& module,std::initializer_list<const char*> categories){
 for(const char* category:categories)if(module.category==category)return true;
 return false;
}

void DrawModules(std::initializer_list<const char*> categories){
 Client::App& app=Client::State();
 std::vector<Client::Module*> modules;
 for(auto& module:app.modules)if(!Client::HiddenFromGui(module)&&InCategories(module,categories))modules.push_back(&module);
 ContentArea("##vanish_scroll",ContentX,ContentY,ContentW,ContentH,true,[&]{
  float scale=MenuUi::Scale>1e-3f?MenuUi::Scale:1.f;
  float avail=ImGui::GetContentRegionAvail().x/scale;
  float columnWidth=(avail-ColumnGap)*.5f;
  if(modules.empty()){
   ImGui::SetCursorPos(ImVec2(0,0));
   Card("empty",avail,"Пусто","В этой категории пока нет доступных модулей.",CardChrome+24+CardBottom,[&]{});
   return;
  }
  struct Entry {Client::Module* module;float height;};
  std::vector<Entry> buckets[2];
  float used[2]{0,0};
  for(Client::Module* module:modules){
   int best=used[0]<=used[1]?0:1;
   float height=ModuleCardHeight(*module);
   buckets[best].push_back({module,height});
   used[best]+=height+12.f;
  }
  float bottom=0;
  for(int column=0;column<2;++column){
   float y=0;
   for(auto& entry:buckets[column]){
    ImGui::SetCursorPos(ImVec2(S(column*(columnWidth+ColumnGap)),S(y)));
    ModuleCard(*entry.module,columnWidth);
    y+=entry.height+12.f;
   }
   bottom=ImMax(bottom,y);
  }
  ImGui::SetCursorPos(ImVec2(0,S(bottom)));
  ImGui::Dummy(ImVec2(1,S(1)));
 });
}

void DrawProfileRow(const std::string& name,float width){
 Client::App& app=Client::State();
 const float rowHeight=74.f;
 ImGui::PushID(name.c_str());
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(12));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(14)));
 if(ImGui::BeginChild("row",ImVec2(S(width),S(rowHeight)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 windowPos=ImGui::GetWindowPos(),windowSize=ImGui::GetWindowSize();
  Remember(("card."+name).c_str(),windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y));
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  const float btnSize=34.f,btnGap=8.f;
  float buttonsW=S(btnSize*2+btnGap);
  bool active=name==app.Profile();
  LabelClipped(ImVec2(p.x,p.y+S(2)),name.c_str(),active?White:Text,20,ImMax(1.f,w-buttonsW-S(12)));
  LabelClipped(ImVec2(p.x,p.y+S(26)),active?"Активный профиль":"Локальный профиль",active?Accent:Muted,15,ImMax(1.f,w-buttonsW-S(12)));
  float btnY=p.y+(ImGui::GetContentRegionAvail().y-S(btnSize))*.5f;
  ImVec2 loadPos(p.x+w-S(btnSize*2+btnGap),btnY),deletePos(p.x+w-S(btnSize),btnY);
  ImVec2 buttonSize(S(btnSize),S(btnSize));
  bool loadClicked=IconAccentButton(("load."+name).c_str(),IconDownload,"Загрузить профиль",loadPos,buttonSize);
  bool deleteClicked=IconDarkButton(("delete."+name).c_str(),IconTrash,"Удалить профиль",deletePos,buttonSize);
  if(loadClicked){
   capture=nullptr;
   if(app.Load(name)){profileName=name;Notify("Профиль загружен: "+name);}
   else Notify(app.Status());
  }
  if(deleteClicked)ImGui::OpenPopup("confirm");
  if(ImGui::BeginPopup("confirm")){
   ImGui::TextUnformatted("Удалить профиль?");
   ImGui::Spacing();
   ImVec2 at=ImGui::GetCursorScreenPos();
   if(IconAccentButton("confirm.delete",IconCheck,"Удалить",at,ImVec2(S(38),S(32)))){
    if(app.Remove(name))Notify("Профиль удалён: "+name);else Notify(app.Status());
    ImGui::CloseCurrentPopup();
   }
   if(IconDarkButton("confirm.cancel",IconClose,"Отмена",ImVec2(at.x+S(46),at.y),ImVec2(S(38),S(32))))ImGui::CloseCurrentPopup();
   ImGui::Dummy(ImVec2(S(84),S(32)));
   ImGui::EndPopup();
  }
  FadeWindow(ImGui::GetWindowDrawList(),contentOpacity);
 }
 ImGui::EndChild();
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();ImGui::PopID();
}

void DrawFriendRow(const std::string& name,float width){
 Client::App& app=Client::State();
 const float rowHeight=74.f;
 ImGui::PushID(name.c_str());
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(12));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(14)));
 if(ImGui::BeginChild("row",ImVec2(S(width),S(rowHeight)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 windowPos=ImGui::GetWindowPos(),windowSize=ImGui::GetWindowSize();
  Remember(("card."+name).c_str(),windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y));
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  const float btnSize=34.f;
  LabelClipped(ImVec2(p.x,p.y+S(2)),name.c_str(),White,20,ImMax(1.f,w-S(btnSize)-S(12)));
  LabelClipped(ImVec2(p.x,p.y+S(26)),"Друг · фильтр TriggerBot и AimAssist",Muted,15,ImMax(1.f,w-S(btnSize)-S(12)));
  float btnY=p.y+(ImGui::GetContentRegionAvail().y-S(btnSize))*.5f;
  ImVec2 at(p.x+w-S(btnSize),btnY);
  if(IconDarkButton(("delete."+name).c_str(),IconTrash,"Удалить друга",at,ImVec2(S(btnSize),S(btnSize))))ImGui::OpenPopup("confirm");
  if(ImGui::BeginPopup("confirm")){
   ImGui::TextUnformatted("Удалить друга?");
   ImGui::Spacing();
   ImVec2 popup=ImGui::GetCursorScreenPos();
   if(IconAccentButton("confirm.delete",IconCheck,"Удалить",popup,ImVec2(S(38),S(32)))){
    if(app.RemoveFriend(name))Notify("Друг удалён: "+name);
    ImGui::CloseCurrentPopup();
   }
   if(IconDarkButton("confirm.cancel",IconClose,"Отмена",ImVec2(popup.x+S(46),popup.y),ImVec2(S(38),S(32))))ImGui::CloseCurrentPopup();
   ImGui::Dummy(ImVec2(S(84),S(32)));
   ImGui::EndPopup();
  }
  FadeWindow(ImGui::GetWindowDrawList(),contentOpacity);
 }
 ImGui::EndChild();
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();ImGui::PopID();
}

void DrawConfigs(){
 Client::App& app=Client::State();
 ContentArea("##vanish_configs",ContentX,ContentY,ContentW,ContentH,true,[&]{
  float scale=MenuUi::Scale>1e-3f?MenuUi::Scale:1.f;
  float avail=ImGui::GetContentRegionAvail().x/scale;
  float columnWidth=(avail-ColumnGap)*.5f;
  const float cardHeight=252.f;
  ImGui::SetCursorPos(ImVec2(0,0));
  SetScope("profiles");
  Card("profile_card",columnWidth,"Профили","Локальные пресеты настроек клиента",cardHeight,[&]{
   float w=ImGui::GetContentRegionAvail().x;
   if(TextRow("name","Имя профиля",profileName)){}
   ImVec2 at=ImGui::GetCursorScreenPos();
   ImVec2 buttonSize(S(44),S(36));
   if(IconAccentButton("save",IconSave,"Сохранить профиль",at,buttonSize)){
    capture=nullptr;
    if(app.Save(profileName))Notify("Профиль сохранён: "+profileName);else Notify(app.Status());
   }
   if(IconDarkButton("load",IconDownload,"Загрузить профиль",ImVec2(at.x+buttonSize.x+S(10),at.y),buttonSize)){
    capture=nullptr;
    if(app.Load(profileName)){profileName=app.Profile();Notify("Профиль загружен: "+profileName);}else Notify(app.Status());
   }
   std::string status=ImGui::GetTime()<messageTime+5.f&&!message.empty()?message:app.Status();
   LabelClipped(ImVec2(at.x,at.y+buttonSize.y+S(14)),status.c_str(),Muted,16,w);
  });
  SetScope("friends");
  ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),0));
  Card("friend_card",columnWidth,"Друзья","Игроки, которых не атакуют TriggerBot и AimAssist",cardHeight,[&]{
   float w=ImGui::GetContentRegionAvail().x;
   if(TextRow("name","Ник игрока",friendName)){}
   ImVec2 at=ImGui::GetCursorScreenPos();
   ImVec2 buttonSize(S(44),S(36));
   if(IconAccentButton("add",IconPlus,"Добавить друга",at,buttonSize)){
    std::string clean=friendName;
    while(!clean.empty()&&(unsigned char)clean.front()<=' ')clean.erase(clean.begin());
    while(!clean.empty()&&(unsigned char)clean.back()<=' ')clean.pop_back();
    if(app.AddFriend(clean)){friendName.clear();Notify("Друг добавлен: "+clean);}
    else Notify(clean.empty()?"Введите ник игрока":(app.IsFriend(clean)?"Этот игрок уже в списке":"Ник должен быть 1–32 символа"));
   }
   LabelClipped(ImVec2(at.x,at.y+buttonSize.y+S(14)),"Друзья сохраняются в активном профиле.",Muted,16,w);
  });
  SetScope("");
  float y=cardHeight+12.f;
  std::vector<std::string> profiles=app.Profiles();
  std::vector<std::string> friends=app.friends;
  float profilesBottom=y,friendsBottom=y;
  if(profiles.empty()){
   ImGui::SetCursorPos(ImVec2(0,S(y)));
   ImVec2 p=ImGui::GetCursorScreenPos();
   LabelClipped(ImVec2(p.x+S(4),p.y+S(6)),"Сохранённых профилей пока нет",Muted,18,ImMax(1.f,S(columnWidth-8)));
   profilesBottom=y+28.f;
  }else{
   SetScope("profiles");
   for(const auto& name:profiles){
    ImGui::SetCursorPos(ImVec2(0,S(y)));
    DrawProfileRow(name,columnWidth);
    y+=74.f+10.f;
   }
   profilesBottom=y;
   SetScope("");
  }
  y=cardHeight+12.f;
  if(friends.empty()){
   ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),S(y)));
   ImVec2 p=ImGui::GetCursorScreenPos();
   LabelClipped(ImVec2(p.x+S(4),p.y+S(6)),"Список друзей пуст",Muted,18,ImMax(1.f,S(columnWidth-8)));
   friendsBottom=y+28.f;
  }else{
   SetScope("friends");
   for(const auto& name:friends){
    ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),S(y)));
    DrawFriendRow(name,columnWidth);
    y+=74.f+10.f;
   }
   friendsBottom=y;
   SetScope("");
  }
  ImGui::SetCursorPos(ImVec2(0,S(ImMax(profilesBottom,friendsBottom)+4.f)));
  ImGui::Dummy(ImVec2(1,S(1)));
 });
}

void InfoLine(const char* id,const char* label,const std::string& value,float width){
 ImVec2 p=ImGui::GetCursorScreenPos();
 Remember(id,p,ImVec2(p.x+S(width),p.y+S(44)));
 Label(ImVec2(p.x,p.y+S(1)),label,Muted,14);
 LabelClipped(ImVec2(p.x,p.y+S(18)),value.c_str(),Text,18,S(width));
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(44)));
}

void DrawCornerHat(ImDrawList* draw,ImVec2 p,ImVec2 winSize,int mode){
 if(mode<=0||mode>4||!draw||!texturesRegistered)return;
 ImTextureData& tex=hatTex[mode-1];
 if(tex.GetTexID()==ImTextureID_Invalid)return;
 ImVec2 a{},b{};
 if(mode==1){
  float sz=S(68.f);
  a=ImVec2(p.x-sz*.24f,p.y-sz*.44f);
  b=ImVec2(a.x+sz,a.y+sz);
 }else if(mode==2){
  float w=S(88.f),h=S(64.f);
  a=ImVec2(p.x+winSize.x*.5f-w*.5f,p.y-h*.72f);
  b=ImVec2(a.x+w,a.y+h);
 }else if(mode==3){
  float sz=S(60.f);
  a=ImVec2(p.x+winSize.x*.5f-sz*.5f,p.y-sz*.78f);
  b=ImVec2(a.x+sz,a.y+sz);
 }else{
  float sz=S(72.f);
  a=ImVec2(p.x+winSize.x-sz-S(92.f),p.y-sz*.86f);
  b=ImVec2(a.x+sz,a.y+sz);
 }
 draw->AddImage(tex.GetTexRef(),a,b,ImVec2(0,0),ImVec2(1,1),Fade(White,contentOpacity));
}

struct BgParticle {
 float x=0,y=0,vx=0,vy=0,size=2,angle=0,spin=0,phase=0,freq=1,depth=1;
 int variant=0;
};

void DrawBackgroundParticles(ImDrawList* draw,ImVec2 display,int mode,float dt,ImU32 accent){
 if(!draw||mode<=0||display.x<16.f||display.y<16.f)return;
 static std::vector<BgParticle> parts;
 static int lastMode=-1;
 static ImVec2 lastDisp{};
 static uint32_t rng=0x9E3779B9u;
 auto nextF=[&](){rng=rng*1664525u+1013904223u;return (rng>>8)*(1.f/16777216.f);};
 const int count=150;
 if(lastMode!=mode||(int)parts.size()!=count||std::abs(lastDisp.x-display.x)>40.f||std::abs(lastDisp.y-display.y)>40.f){
  parts.resize(count);
  lastMode=mode;lastDisp=display;
  for(auto& pt:parts){
   pt.depth=0.35f+0.65f*nextF();
   pt.x=nextF()*display.x;
   pt.y=nextF()*display.y;
   pt.phase=nextF()*6.28318f;
   pt.freq=0.8f+1.6f*nextF();
   pt.angle=nextF()*6.28318f;
   pt.spin=(nextF()-0.5f)*3.2f;
   pt.size=1.8f+4.2f*pt.depth;
   pt.vx=(nextF()-0.5f)*18.f;
   pt.vy=(mode==4?-(45.f+85.f*pt.depth):(35.f+75.f*pt.depth));
   pt.variant=(int)(nextF()*4.f);
  }
 }
 float t=(float)ImGui::GetTime();
 float wind=std::sin(t*0.35f)*22.f+std::sin(t*0.85f)*10.f;
 for(auto& pt:parts){
  pt.phase+=dt*pt.freq;
  pt.angle+=dt*pt.spin;
  float flutter=std::sin(pt.phase)*(mode==1?14.f:(mode==4?18.f:38.f))*pt.depth;
  if(mode==3)pt.x+=(wind*0.7f-24.f+flutter)*dt;
  else pt.x+=(wind*0.5f+pt.vx+flutter)*dt;
  pt.y+=pt.vy*dt;
  if(pt.x<-20.f)pt.x=display.x+18.f;
  if(pt.x>display.x+20.f)pt.x=-18.f;
  if(mode==4){
   if(pt.y<-20.f){pt.y=display.y+12.f;pt.x=nextF()*display.x;}
  }else{
   if(pt.y>display.y+20.f){pt.y=-16.f;pt.x=nextF()*display.x;}
  }
  float a=0.28f+0.55f*pt.depth;
  if(mode==1){
   float r=pt.size*0.68f;
   draw->AddCircleFilled(ImVec2(pt.x,pt.y),r*2.2f,IM_COL32(220,235,255,(int)(a*48)),10);
   draw->AddCircleFilled(ImVec2(pt.x,pt.y),r,IM_COL32(242,248,255,(int)(a*220)),10);
  }else if(mode==2||mode==3){
   static const ImU32 leafCols[4]={IM_COL32(228,104,34,255),IM_COL32(242,168,38,255),IM_COL32(198,62,38,255),IM_COL32(214,132,42,255)};
   ImU32 baseCol=(mode==2)?leafCols[pt.variant&3]:((pt.variant&1)?IM_COL32(252,182,208,255):IM_COL32(255,222,235,255));
   ImU32 col=(baseCol&~IM_COL32_A_MASK)|((ImU32)(a*225)<<IM_COL32_A_SHIFT);
   float rx=pt.size*1.8f,ry=pt.size*0.95f*(0.35f+0.65f*std::abs(std::cos(pt.angle*0.7f)));
   float ca=std::cos(pt.angle),sa=std::sin(pt.angle);
   auto rot=[&](float lx,float ly){return ImVec2(pt.x+lx*ca-ly*sa,pt.y+lx*sa+ly*ca);};
   draw->AddQuadFilled(rot(-rx,0),rot(0,-ry),rot(rx,0),rot(0,ry),col);
  }else{
   float r=pt.size*0.55f;
   ImU32 glow=(accent&~IM_COL32_A_MASK)|((ImU32)(a*95)<<IM_COL32_A_SHIFT);
   ImU32 core=(IM_COL32(255,245,235,255)&~IM_COL32_A_MASK)|((ImU32)(a*235)<<IM_COL32_A_SHIFT);
   draw->AddLine(ImVec2(pt.x,pt.y),ImVec2(pt.x-pt.vx*0.04f,pt.y-pt.vy*0.06f),glow,r*2.f);
   draw->AddCircleFilled(ImVec2(pt.x,pt.y),r*2.1f,glow,10);
   draw->AddCircleFilled(ImVec2(pt.x,pt.y),r,core,8);
  }
 }
}

void DrawProfilePage(){
 Client::App& app=Client::State();
 const SystemInfo& info=Info();
 std::string customNick=std::get<std::string>(app.Option("profile_nick").value);
 const std::string& displayNick=customNick.empty()?info.user:customNick;
 auto& statusChoice=std::get<Client::Choice>(app.Option("profile_status").value);
 int statusIdx=std::clamp(statusChoice.selected,0,3);
 static const ImU32 statusCols[4]={
  IM_COL32(67,181,129,255),
  IM_COL32(250,166,26,255),
  IM_COL32(240,71,71,255),
  IM_COL32(116,127,141,255)
 };
 static const char* const statusLabels[4]={"в сети","не активен","не беспокоить","невидимка"};
 int bannerMode=std::get<Client::Choice>(app.Option("banner_effect").value).selected;
 int frameMode=std::get<Client::Choice>(app.Option("avatar_frame").value).selected;
 auto accentArr=std::get<std::array<float,4>>(app.Option("accent").value);
 const float bannerImgH=195.f;
 const float headerH=bannerImgH+48.f;

 ImVec2 winPos=ImGui::GetWindowPos();
 ImVec2 hp(winPos.x+S(ContentX),winPos.y+S(16.f));
 float cardW=S(ContentW);
 ImVec2 imgMax(hp.x+cardW,hp.y+S(bannerImgH));
 ImDrawList* draw=ImGui::GetWindowDrawList();
 if(texturesRegistered&&activeBannerTex&&activeBannerTex->GetTexID()!=ImTextureID_Invalid){
  draw->AddImageRounded(activeBannerTex->GetTexRef(),hp,imgMax,ImVec2(0,0),ImVec2(1,0.985f),Fade(White,.92f*contentOpacity),S(16),ImDrawFlags_RoundCornersTop);
 }else{
  Rect(hp,imgMax,Fade(Panel,contentOpacity),16);
 }
 if(bannerMode>0){
  draw->PushClipRect(hp,imgMax,true);
  ProfileShaders::ShaderCall bc{};
  bc.kind=2;bc.mode=bannerMode;bc.time=(float)ImGui::GetTime();
  bc.rectMin=hp;bc.rectMax=imgMax;bc.displaySize=ImGui::GetIO().DisplaySize;
  bc.accent[0]=accentArr[0];bc.accent[1]=accentArr[1];bc.accent[2]=accentArr[2];
  ProfileShaders::Enqueue(draw,bc);
  draw->PopClipRect();
 }
 draw->AddRectFilledMultiColor(ImVec2(hp.x,hp.y+S(bannerImgH-96.f)),ImVec2(imgMax.x,imgMax.y+2.f),
  IM_COL32(20,20,20,0),IM_COL32(20,20,20,0),
  Fade(Base,contentOpacity),Fade(Base,contentOpacity));
 Remember("profile.banner",hp,imgMax);

 ImVec2 avatarCenter(hp.x+S(82),hp.y+S(bannerImgH-22.f));
 float avR=S(48),cutR=S(56);
 draw->AddCircleFilled(avatarCenter,cutR,Fade(Base,contentOpacity),64);
 ImVec2 avMin(avatarCenter.x-avR,avatarCenter.y-avR),avMax(avatarCenter.x+avR,avatarCenter.y+avR);
 if(texturesRegistered&&activeAvatarTex&&activeAvatarTex->GetTexID()!=ImTextureID_Invalid){
  draw->AddImageRounded(activeAvatarTex->GetTexRef(),avMin,avMax,ImVec2(0,0),ImVec2(1,1),Fade(White,contentOpacity),avR);
 }else{
  draw->AddCircleFilled(avatarCenter,avR,Fade(Raised,contentOpacity),48);
  DrawIcon(draw,avatarCenter,IconPerson,White,S(38));
 }
 if(frameMode>0){
  float pad=S(12);
  ProfileShaders::ShaderCall fc{};
  fc.kind=1;fc.mode=frameMode;fc.time=(float)ImGui::GetTime();
  fc.rectMin=ImVec2(avMin.x-pad,avMin.y-pad);fc.rectMax=ImVec2(avMax.x+pad,avMax.y+pad);
  fc.displaySize=ImGui::GetIO().DisplaySize;
  fc.radius=avR+S(1.5f);
  fc.accent[0]=accentArr[0];fc.accent[1]=accentArr[1];fc.accent[2]=accentArr[2];
  ProfileShaders::Enqueue(draw,fc);
 }

 bool avHovered=ImGui::IsMouseHoveringRect(avMin,avMax);
 if(avHovered&&ImGui::IsMouseDoubleClicked(0))ImGui::OpenPopup("##avatar_popup");
 else if(!avHovered&&ImGui::IsMouseHoveringRect(hp,imgMax)&&ImGui::IsMouseDoubleClicked(0))ImGui::OpenPopup("##banner_popup");

 float tx=hp.x+S(154),ty=hp.y+S(bannerImgH-24.f);
 Label(ImVec2(tx,ty-S(10)),displayNick.c_str(),Fade(White,contentOpacity),28);
 float nameW=TextSize(displayNick.c_str(),28).x;
 ImVec2 nameMin(tx,ty-S(10)),nameMax(tx+ImMax(nameW,S(48)),ty+S(20));
 if(ImGui::IsMouseHoveringRect(nameMin,nameMax)&&ImGui::IsMouseDoubleClicked(0)){
  std::snprintf(nickEditBuf,sizeof(nickEditBuf),"%s",displayNick.c_str());
  ImGui::OpenPopup("##nick_popup");
 }
 ImVec2 badgeP(tx+nameW+S(10),ty-S(6));
 Rect(badgeP,ImVec2(badgeP.x+S(52),badgeP.y+S(20)),Fade(IM_COL32(62,24,28,220),contentOpacity),5);
 LabelCentered(ImVec2(badgeP.x+S(26),badgeP.y+S(10)),"STAFF",Fade(IM_COL32(210,88,96,255),contentOpacity),11);

 draw->AddCircleFilled(ImVec2(tx+S(5),ty+S(28)),S(4.f),Fade(statusCols[statusIdx],contentOpacity),16);
 std::string statusLine=std::string(statusLabels[statusIdx])+"  ·  Профиль: "+app.Profile();
 Label(ImVec2(tx+S(16),ty+S(20)),statusLine.c_str(),Fade(Muted,contentOpacity),15);
 float statusW=TextSize(statusLabels[statusIdx],15).x+S(22);
 if(ImGui::IsMouseHoveringRect(ImVec2(tx,ty+S(18)),ImVec2(tx+statusW,ty+S(38)))&&ImGui::IsMouseClicked(0)){
  ImGui::OpenPopup("##status_popup");
 }

 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(10),S(8)));
 if(ImGui::BeginPopup("##avatar_popup")){
  if(ImGui::MenuItem("Загрузить аватар...")){PickAndApplyProfileImage(true);}
  if(ImGui::MenuItem("Сбросить по умолчанию")){
   ReplaceProfileTexture(activeAvatarTex,ProfileAssets::AvatarRgba,ProfileAssets::AvatarW,ProfileAssets::AvatarH);
   app.Option("profile_avatar").value=std::string("");app.Changed();
  }
  ImGui::EndPopup();
 }
 if(ImGui::BeginPopup("##banner_popup")){
  if(ImGui::MenuItem("Загрузить баннер...")){PickAndApplyProfileImage(false);}
  if(ImGui::MenuItem("Сбросить по умолчанию")){
   ReplaceProfileTexture(activeBannerTex,ProfileAssets::BannerRgba,ProfileAssets::BannerW,ProfileAssets::BannerH);
   app.Option("profile_banner").value=std::string("");app.Changed();
  }
  ImGui::EndPopup();
 }
 if(ImGui::BeginPopup("##nick_popup")){
  ImGui::SetNextItemWidth(S(180));
  bool enter=ImGui::InputText("##nick_in",nickEditBuf,sizeof(nickEditBuf),ImGuiInputTextFlags_EnterReturnsTrue);
  if(ImGui::Button("Сохранить",ImVec2(S(86),0))||enter){
   app.Option("profile_nick").value=std::string(nickEditBuf);app.Changed();ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if(ImGui::Button("Сброс",ImVec2(S(86),0))){
   app.Option("profile_nick").value=std::string("");app.Changed();ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
 }
 if(ImGui::BeginPopup("##status_popup")){
  for(int i=0;i<4;++i){
   if(ImGui::MenuItem(statusLabels[i],nullptr,statusIdx==i)){
    statusChoice.selected=i;app.Changed();
   }
  }
  ImGui::EndPopup();
 }
 ImGui::PopStyleVar();

 float cardsTop=16.f+headerH;
 float cardsH=(ContentH+ContentY)-cardsTop;
 ContentArea("##vanish_profile_cards",ContentX,cardsTop,ContentW,cardsH,true,[&]{
  float scale=MenuUi::Scale>1e-3f?MenuUi::Scale:1.f;
  float avail=ImGui::GetContentRegionAvail().x/scale;
  float columnWidth=(avail-ColumnGap)*.5f;
  float informationHeight=CardChrome+3.f*44.f-RowGap+CardBottom;
  float customHeight=CardChrome+9.f*RowChoice-RowGap+CardBottom;
  float settingsHeight=CardChrome+(RowSlider+RowColor+RowSlider+RowToggle)-RowGap+CardBottom;
  float unhookHeight=CardChrome+52.f;

  ImGui::SetCursorPos(ImVec2(0,0));
  Card("information",columnWidth,"Information","Система и производительность",informationHeight,[&]{
   SetScope("profile.info");
   char ram[48];std::snprintf(ram,sizeof(ram),"%.1f GB",info.ram/1024.0/1024.0/1024.0);
   InfoLine("cpu","CPU",info.cpu,columnWidth-32.f);
   InfoLine("ram","RAM",ram,columnWidth-32.f);
   InfoLine("gpu","GPU",info.gpu,columnWidth-32.f);
   SetScope("");
  });

  ImGui::SetCursorPos(ImVec2(0,S(informationHeight+12.f)));
  SetScope("profile.custom");
  Card("customization",columnWidth,"Кастомизация","Эффекты, стекло, шапки и цвета",customHeight,[&]{
   for(const char* id:{"bg_effect","corner_hat","avatar_frame","banner_effect","gui_style","gui_opacity","panel_color","border_color","border_thickness"}){
    Client::Setting& setting=app.Option(id);
    if(SettingRow(setting,capture))app.Changed();
   }
  });
  SetScope("");

  ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),0));
  SetScope("profile");
  Card("interface",columnWidth,"Настройки","Настройте клиент под себя",settingsHeight,[&]{
   for(const char* id:{"scale","accent","animation","autosave"}){
    Client::Setting& setting=app.Option(id);
    if(SettingRow(setting,capture))app.Changed();
   }
  });
  SetScope("");

  ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),S(settingsHeight+12.f)));
  Card("unhook_card",columnWidth,"Unhook","Полная выгрузка клиента из игры для обхода проверки",unhookHeight,[&]{
   ImVec2 uPos=ImGui::GetCursorScreenPos();
   float uw=ImGui::GetContentRegionAvail().x;
   ImVec2 uSize(uw,S(42));
   bool clicked=ImGui::InvisibleButton("##unhook",uSize);
   bool hov=ImGui::IsItemHovered();
   Rect(uPos,ImVec2(uPos.x+uSize.x,uPos.y+uSize.y),Fade(hov?IM_COL32(62,24,29,255):IM_COL32(44,20,24,255),contentOpacity),10);
   ImGui::GetWindowDrawList()->AddRect(uPos,ImVec2(uPos.x+uSize.x,uPos.y+uSize.y),Fade(IM_COL32(95,36,42,200),contentOpacity),S(10),0,S(1));
   LabelCentered(ImVec2(uPos.x+uSize.x*.5f,uPos.y+uSize.y*.5f),"Unhook",Fade(IM_COL32(214,92,100,255),contentOpacity),18);
   if(clicked&&unhookHandler){visible=false;capture=nullptr;CloseSearch();unhookHandler();}
  });

  float leftBot=informationHeight+12.f+customHeight;
  float rightBot=settingsHeight+12.f+unhookHeight;
  ImGui::SetCursorPos(ImVec2(0,S(ImMax(leftBot,rightBot)+4.f)));
  ImGui::Dummy(ImVec2(1,S(1)));
 });
}

struct Vec3f {float x,y,z;};
Vec3f RotateY(Vec3f v,float a){float c=std::cos(a),s=std::sin(a);return {v.x*c+v.z*s,v.y,-v.x*s+v.z*c};}
Vec3f RotateX(Vec3f v,float a){float c=std::cos(a),s=std::sin(a);return {v.x,v.y*c-v.z*s,v.y*s+v.z*c};}
Vec3f Cross(Vec3f a,Vec3f b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float Dot(Vec3f a,Vec3f b){return a.x*b.x+a.y*b.y+a.z*b.z;}

ImU32 ShadeColor(ImU32 base,float factor){
 int r=(int)std::clamp(((base>>IM_COL32_R_SHIFT)&255)*factor,0.f,255.f);
 int g=(int)std::clamp(((base>>IM_COL32_G_SHIFT)&255)*factor,0.f,255.f);
 int b=(int)std::clamp(((base>>IM_COL32_B_SHIFT)&255)*factor,0.f,255.f);
 int a=(base>>IM_COL32_A_SHIFT)&255;
 return IM_COL32(r,g,b,a);
}

struct McQuad {
 ImVec2 pts[4];
 ImVec2 uvs[4];
 float depth;
 ImU32 color;
 bool textured=false;
};

void EmitBox3D(std::vector<McQuad>& quads,Vec3f lo,Vec3f hi,float yaw,float pitch,ImVec2 center,float scalePx,const ImU32 faceColors[6]){
 Vec3f corners[8];
 for(int i=0;i<8;++i){
  Vec3f p{(i&1?hi.x:lo.x),(i&2?hi.y:lo.y)-1.0f,(i&4?hi.z:lo.z)};
  p=RotateX(RotateY(p,yaw),pitch);
  corners[i]=p;
 }
 auto project=[&](Vec3f v){
  float z=3.6f-v.z;
  float f=scalePx/std::max(0.4f,z);
  return ImVec2(center.x+v.x*f,center.y-v.y*f);
 };
 static const int faces[6][4]={{1,0,2,3},{4,5,7,6},{0,4,6,2},{5,1,3,7},{0,1,5,4},{6,7,3,2}};
 Vec3f lightDir{0.35f,0.75f,0.56f};
 float len=std::sqrt(Dot(lightDir,lightDir));lightDir={lightDir.x/len,lightDir.y/len,lightDir.z/len};
 for(int f=0;f<6;++f){
  Vec3f v0=corners[faces[f][0]],v1=corners[faces[f][1]],v2=corners[faces[f][2]],v3=corners[faces[f][3]];
  Vec3f e1{v1.x-v0.x,v1.y-v0.y,v1.z-v0.z},e2{v2.x-v0.x,v2.y-v0.y,v2.z-v0.z};
  Vec3f n=Cross(e1,e2);
  if(n.z<=0.f)continue;
  float nLen=std::sqrt(Dot(n,n));
  if(nLen>1e-5f){n.x/=nLen;n.y/=nLen;n.z/=nLen;}
  float diff=0.58f+0.42f*std::max(0.f,Dot(n,lightDir));
  McQuad q;
  q.pts[0]=project(v0);q.pts[1]=project(v1);q.pts[2]=project(v2);q.pts[3]=project(v3);
  q.depth=(v0.z+v1.z+v2.z+v3.z)*.25f;
  q.color=ShadeColor(faceColors[f],diff);
  q.textured=false;
  quads.push_back(q);
 }
}

void EmitSkinBox3D(std::vector<McQuad>& quads,Vec3f lo,Vec3f hi,int tx,int ty,int tw,int th,int td,float yaw,float pitch,ImVec2 center,float scalePx){
 Vec3f corners[8];
 for(int i=0;i<8;++i){
  Vec3f p{(i&1?hi.x:lo.x),(i&2?hi.y:lo.y)-1.0f,(i&4?hi.z:lo.z)};
  p=RotateX(RotateY(p,yaw),pitch);
  corners[i]=p;
 }
 auto project=[&](Vec3f v){
  float z=3.6f-v.z;
  float f=scalePx/std::max(0.4f,z);
  return ImVec2(center.x+v.x*f,center.y-v.y*f);
 };

 static const int faces[6][4]={{1,0,2,3},{4,5,7,6},{0,4,6,2},{5,1,3,7},{0,1,5,4},{6,7,3,2}};
 const float inv=1.f/64.f;
 const float uvRects[6][4]={
  {(tx+td+tw+td)*inv, (ty+td)*inv, (tx+td+tw+td+tw)*inv, (ty+td+th)*inv},
  {(tx+td)*inv,       (ty+td)*inv, (tx+td+tw)*inv,       (ty+td+th)*inv},
  {(tx)*inv,          (ty+td)*inv, (tx+td)*inv,          (ty+td+th)*inv},
  {(tx+td+tw)*inv,    (ty+td)*inv, (tx+td+tw+td)*inv,    (ty+td+th)*inv},
  {(tx+td+tw)*inv,    (ty)*inv,    (tx+td+tw+tw)*inv,    (ty+td)*inv},
  {(tx+td)*inv,       (ty)*inv,    (tx+td+tw)*inv,       (ty+td)*inv}
 };
 Vec3f lightDir{0.35f,0.75f,0.56f};
 float len=std::sqrt(Dot(lightDir,lightDir));lightDir={lightDir.x/len,lightDir.y/len,lightDir.z/len};
 for(int f=0;f<6;++f){
  Vec3f v0=corners[faces[f][0]],v1=corners[faces[f][1]],v2=corners[faces[f][2]],v3=corners[faces[f][3]];
  Vec3f e1{v1.x-v0.x,v1.y-v0.y,v1.z-v0.z},e2{v2.x-v0.x,v2.y-v0.y,v2.z-v0.z};
  Vec3f n=Cross(e1,e2);
  if(n.z<=0.f)continue;
  float nLen=std::sqrt(Dot(n,n));
  if(nLen>1e-5f){n.x/=nLen;n.y/=nLen;n.z/=nLen;}
  float diff=0.68f+0.32f*std::max(0.f,Dot(n,lightDir));
  McQuad q;
  q.pts[0]=project(v0);q.pts[1]=project(v1);q.pts[2]=project(v2);q.pts[3]=project(v3);
  float u0=uvRects[f][0],v0t=uvRects[f][1],u1=uvRects[f][2],v1b=uvRects[f][3];
  q.uvs[0]=ImVec2(u0,v1b);q.uvs[1]=ImVec2(u1,v1b);q.uvs[2]=ImVec2(u1,v0t);q.uvs[3]=ImVec2(u0,v0t);
  q.depth=(v0.z+v1.z+v2.z+v3.z)*.25f;
  q.color=ShadeColor(White,diff);
  q.textured=true;
  quads.push_back(q);
 }
}

void DrawMinecraftPlayer3D(ImDrawList* draw,ImVec2 center,float scalePx,float yaw,float pitch,bool showHands,ImVec2& outHeadTop,ImVec2& outFeetBottom,ImVec2 boxPts[8]){
 std::vector<McQuad> quads;
 quads.reserve(48);

 if(MenuUi::HasMcTextures()){

  EmitSkinBox3D(quads,{-0.25f,0.0f,-0.125f},{-0.002f,0.75f,0.125f},0,16,4,12,4,yaw,pitch,center,scalePx);
  EmitSkinBox3D(quads,{0.002f,0.0f,-0.125f},{0.25f,0.75f,0.125f},16,48,4,12,4,yaw,pitch,center,scalePx);
  EmitSkinBox3D(quads,{-0.25f,0.75f,-0.125f},{0.25f,1.50f,0.125f},16,16,8,12,4,yaw,pitch,center,scalePx);
  EmitSkinBox3D(quads,{-0.505f,0.75f,-0.125f},{-0.255f,1.50f,0.125f},40,16,4,12,4,yaw,pitch,center,scalePx);
  EmitSkinBox3D(quads,{0.255f,0.75f,-0.125f},{0.505f,1.50f,0.125f},32,48,4,12,4,yaw,pitch,center,scalePx);
  EmitSkinBox3D(quads,{-0.25f,1.50f,-0.25f},{0.25f,2.00f,0.25f},0,0,8,8,8,yaw,pitch,center,scalePx);
 }else{
  const ImU32 skin=IM_COL32(198,156,114,255),hair=IM_COL32(59,38,24,255),shirt=IM_COL32(41,152,160,255),pants=IM_COL32(55,58,168,255);
  const ImU32 legC[6]={pants,pants,pants,pants,pants,pants},torC[6]={shirt,shirt,shirt,shirt,pants,shirt},armC[6]={skin,skin,skin,skin,skin,shirt},hedC[6]={hair,skin,skin,skin,skin,hair};
  EmitBox3D(quads,{-0.25f,0.0f,-0.125f},{0.0f,0.75f,0.125f},yaw,pitch,center,scalePx,legC);
  EmitBox3D(quads,{0.0f,0.0f,-0.125f},{0.25f,0.75f,0.125f},yaw,pitch,center,scalePx,legC);
  EmitBox3D(quads,{-0.25f,0.75f,-0.125f},{0.25f,1.50f,0.125f},yaw,pitch,center,scalePx,torC);
  EmitBox3D(quads,{-0.50f,0.75f,-0.125f},{-0.25f,1.50f,0.125f},yaw,pitch,center,scalePx,armC);
  EmitBox3D(quads,{0.25f,0.75f,-0.125f},{0.50f,1.50f,0.125f},yaw,pitch,center,scalePx,armC);
  EmitBox3D(quads,{-0.25f,1.50f,-0.25f},{0.25f,2.00f,0.25f},yaw,pitch,center,scalePx,hedC);
 }

 if(showHands){
  const ImU32 blade=IM_COL32(78,72,82,255);
  const ImU32 hilt=IM_COL32(116,84,54,255);
  const ImU32 hiltCols[6]={hilt,hilt,hilt,hilt,hilt,hilt};
  const ImU32 bladeCols[6]={blade,blade,blade,blade,blade,blade};
  EmitBox3D(quads,{-0.42f,0.70f,0.12f},{-0.35f,0.82f,0.34f},yaw,pitch,center,scalePx,hiltCols);
  EmitBox3D(quads,{-0.41f,0.74f,0.34f},{-0.36f,0.84f,0.88f},yaw,pitch,center,scalePx,bladeCols);
 }

 std::sort(quads.begin(),quads.end(),[](const McQuad& a,const McQuad& b){return a.depth<b.depth;});
 ImTextureRef steveRef=MenuUi::SteveTexture();
 for(const auto& q:quads){
  if(q.textured&&MenuUi::HasMcTextures())
   draw->AddImageQuad(steveRef,q.pts[0],q.pts[1],q.pts[2],q.pts[3],q.uvs[0],q.uvs[1],q.uvs[2],q.uvs[3],Fade(q.color,contentOpacity));
  else
   draw->AddConvexPolyFilled(q.pts,4,Fade(q.color,contentOpacity));
 }

 auto projectPt=[&](Vec3f v){
  v.y-=1.0f;
  v=RotateX(RotateY(v,yaw),pitch);
  float z=3.6f-v.z;
  float f=scalePx/std::max(0.4f,z);
  return ImVec2(center.x+v.x*f,center.y-v.y*f);
 };
 outHeadTop=projectPt({0.f,2.04f,0.f});
 outFeetBottom=projectPt({0.f,-0.02f,0.f});
 for(int i=0;i<8;++i){
  boxPts[i]=projectPt({i&1?0.42f:-0.42f,i&2?2.02f:-0.02f,i&4?0.34f:-0.34f});
 }
}

void DrawEspPreviewBox(ImDrawList* draw,const ImVec2 pts[8],ImU32 color,float thickness,int mode,bool volume){
 float t=std::max(S(1.2f),S(thickness*.75f));
 if(mode==0){
  ImVec2 lo(FLT_MAX,FLT_MAX),hi(-FLT_MAX,-FLT_MAX);
  for(int i=0;i<8;++i){lo.x=ImMin(lo.x,pts[i].x);lo.y=ImMin(lo.y,pts[i].y);hi.x=ImMax(hi.x,pts[i].x);hi.y=ImMax(hi.y,pts[i].y);}
  draw->AddRect(lo,hi,Fade(color,.45f),0.f,0,t);
  float length=ImMin(S(24),ImMin(hi.x-lo.x,hi.y-lo.y)*.28f);
  float ct=t+S(1.f);
  draw->AddLine(lo,ImVec2(lo.x+length,lo.y),color,ct);draw->AddLine(lo,ImVec2(lo.x,lo.y+length),color,ct);
  draw->AddLine(ImVec2(hi.x,lo.y),ImVec2(hi.x-length,lo.y),color,ct);draw->AddLine(ImVec2(hi.x,lo.y),ImVec2(hi.x,lo.y+length),color,ct);
  draw->AddLine(ImVec2(lo.x,hi.y),ImVec2(lo.x+length,hi.y),color,ct);draw->AddLine(ImVec2(lo.x,hi.y),ImVec2(lo.x,hi.y-length),color,ct);
  draw->AddLine(hi,ImVec2(hi.x-length,hi.y),color,ct);draw->AddLine(hi,ImVec2(hi.x,hi.y-length),color,ct);
  return;
 }
 static const int edges[12][2]={{0,1},{0,2},{0,4},{1,3},{1,5},{2,3},{2,6},{3,7},{4,5},{4,6},{5,7},{6,7}};
 static const int faces[6][4]={{0,2,6,4},{1,3,7,5},{0,1,5,4},{2,3,7,6},{0,1,3,2},{4,5,7,6}};
 if(volume){
  ImU32 fill=Fade(color,.14f);
  for(const auto& f:faces){ImVec2 poly[4]={pts[f[0]],pts[f[1]],pts[f[2]],pts[f[3]]};draw->AddConvexPolyFilled(poly,4,fill);}
 }
 for(const auto& e:edges)draw->AddLine(pts[e[0]],pts[e[1]],color,t);
}

void DrawPreviewPill(ImDrawList* draw,ImVec2 center,const std::vector<std::pair<std::string,ImU32>>& segs,float fontSize,bool bg){
 if(segs.empty())return;
 float spaceW=TextSize("  ",fontSize).x;
 float totalW=0,maxH=0;
 std::vector<ImVec2> sizes(segs.size());
 for(size_t i=0;i<segs.size();++i){
  sizes[i]=TextSize(segs[i].first.c_str(),fontSize);
  totalW+=sizes[i].x+(i+1<segs.size()?spaceW:0.f);
  maxH=ImMax(maxH,sizes[i].y);
 }
 float padX=S(12),padY=S(6),pw=totalW+padX*2.f,ph=maxH+padY*2.f;
 ImVec2 a(center.x-pw*.5f,center.y-ph*.5f),b(center.x+pw*.5f,center.y+ph*.5f);
 if(bg)Rect(a,b,IM_COL32(20,20,24,228),ph*.5f/(MenuUi::Scale>1e-3f?MenuUi::Scale:1.f));
 float x=a.x+padX;
 for(size_t i=0;i<segs.size();++i){
  Label(ImVec2(x,center.y-sizes[i].y*.5f),segs[i].first.c_str(),segs[i].second,fontSize);
  x+=sizes[i].x+spaceW;
 }
}

void PreviewCard(Client::Module& esp,float width,float height){
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(14));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(16)));
 if(ImGui::BeginChild("preview",ImVec2(S(width),S(height)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 windowPos=ImGui::GetWindowPos(),windowSize=ImGui::GetWindowSize();
  Remember("visual.preview",windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y));
  ImDrawList* draw=ImGui::GetWindowDrawList();
  draw->AddRect(windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y),Line,S(14),0,S(1));
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  float availH=ImGui::GetContentRegionAvail().y;
  LabelCentered(ImVec2(p.x+w*.5f,p.y+S(12)),"Превью Nametags и ESP",Text,18);
  float topOff=S(36);
  ImVec2 canvas(p.x+S(14),p.y+topOff);
  float canvasW=w-S(28),canvasH=availH-topOff-S(8);
  ImGui::SetCursorScreenPos(canvas);
  ImGui::InvisibleButton("##preview_orbit",ImVec2(canvasW,canvasH));
  if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0)){
   ImVec2 d=ImGui::GetIO().MouseDelta;
   previewYaw+=d.x*0.01f;
   previewPitch=std::clamp(previewPitch+d.y*0.01f,-0.85f,0.85f);
  }
  Rect(canvas,ImVec2(canvas.x+canvasW,canvas.y+canvasH),IM_COL32(20,20,20,255),14);
  draw->AddRect(canvas,ImVec2(canvas.x+canvasW,canvas.y+canvasH),Line,S(14),0,S(1));
  draw->PushClipRect(canvas,ImVec2(canvas.x+canvasW,canvas.y+canvasH),true);

  ImVec2 center(canvas.x+canvasW*.5f,canvas.y+canvasH*.53f);
  float scalePx=S(560.f);
  ImVec2 headTop{},feetBot{},boxPts[8]{};
  bool showHands=Bool(esp,"nametags")&&Bool(esp,"hands");
  DrawMinecraftPlayer3D(draw,center,scalePx,previewYaw,previewPitch,showHands,headTop,feetBot,boxPts);

  if(Bool(esp,"boxes")){
   auto color=Value<std::array<float,4>>(esp,"boxColor");
   ImU32 box=ImGui::ColorConvertFloat4ToU32(ImVec4(color[0],color[1],color[2],color[3]));
   int mode=Value<Client::Choice>(esp,"mode").selected;
   bool volume=Value<bool>(esp,"volume");
   float thickness=Value<float>(esp,"thickness");
   DrawEspPreviewBox(draw,boxPts,box,thickness,mode,volume);
  }

  bool bg=Bool(esp,"background");
  if(Bool(esp,"nametags")){
   std::vector<std::pair<std::string,ImU32>> segs={{"Nickname player",White}};
   if(Bool(esp,"health"))segs.push_back({"20hp",IM_COL32(138,206,138,255)});
   if(Bool(esp,"ping"))segs.push_back({"13 ping",IM_COL32(204,146,146,255)});
   DrawPreviewPill(draw,ImVec2(headTop.x,headTop.y-S(26)),segs,16.5f,bg);
   if(Bool(esp,"armor")){
    float iconSz=S(23),gap=S(7),padX=S(12),padY=S(5);
    float pw=4*iconSz+3*gap+padX*2.f,ph=iconSz+padY*2.f;
    float cy=headTop.y-S(60);
    ImVec2 a(headTop.x-pw*.5f,cy-ph*.5f),b(headTop.x+pw*.5f,cy+ph*.5f);
    if(bg)Rect(a,b,IM_COL32(20,20,24,228),ph*.5f/(MenuUi::Scale>1e-3f?MenuUi::Scale:1.f));
    float ix=a.x+padX;
    if(MenuUi::HasMcTextures()){
     ImTextureRef armorRef=MenuUi::ArmorAtlasTexture();
     const float rowV0=1.f/6.f,rowV1=2.f/6.f;
     for(int c=0;c<4;++c){
      draw->AddImage(armorRef,ImVec2(ix,cy-iconSz*.5f),ImVec2(ix+iconSz,cy+iconSz*.5f),
       ImVec2(c/4.f,rowV0),ImVec2((c+1)/4.f,rowV1),Fade(White,contentOpacity));
      ix+=iconSz+gap;
     }
    }else{
     static const int armorIcons[4]={IconHelmet,IconChestplate,IconLeggings,IconBoots};
     for(int icon:armorIcons){
      DrawIcon(draw,ImVec2(ix+iconSz*.5f,cy),icon,IM_COL32(140,210,255,255),iconSz);
      ix+=iconSz+gap;
     }
    }
   }
   if(showHands)DrawPreviewPill(draw,ImVec2(feetBot.x,feetBot.y+S(26)),{{"Незеритовый меч",White}},16.5f,bg);
  }

  draw->PopClipRect();
  FadeWindow(draw,contentOpacity);
 }
 ImGui::EndChild();
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();
}

void ModuleCardTwoCol(Client::Module& module,float width){
 Client::App& app=Client::State();
 float innerW=width-32.f;
 float colW=(innerW-ColumnGap)*.5f;
 std::vector<int> cols[2];
 float heights[2]{(float)RowBind,0.f};
 for(int i=0;i<(int)module.settings.size();++i){
  int b=heights[0]<=heights[1]?0:1;
  cols[b].push_back(i);
  heights[b]+=SettingRowHeight(module.settings[i]);
 }
 float bodyH=ImMax(heights[0],heights[1]);
 float cardH=CardChrome+bodyH-RowGap+CardBottom;
 ImGui::PushID(module.id.c_str());
 ImGui::PushStyleColor(ImGuiCol_ChildBg,ImGui::ColorConvertU32ToFloat4(Panel));
 ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,S(14));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(16),S(16)));
 SetScope(module.id.c_str());
 if(ImGui::BeginChild("card2",ImVec2(S(width),S(cardH)),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 windowPos=ImGui::GetWindowPos(),windowSize=ImGui::GetWindowSize();
  Remember("card",windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y));
  ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
  ImDrawList* draw=ImGui::GetWindowDrawList();
  draw->AddRect(windowPos,ImVec2(windowPos.x+windowSize.x,windowPos.y+windowSize.y),Line,S(14),0,S(1));
  LabelClipped(p,module.label.c_str(),White,22,ImMax(1.f,w-S(48)));
  bool enabled=module.enabled;
  if(ToggleAt("##enabled",enabled,ImVec2(p.x+w-S(40),p.y+S(2)),"toggle"))app.SetEnabled(module,enabled);
  LabelClipped(ImVec2(p.x,p.y+S(25)),module.description.c_str(),Muted,16,w);
  draw->AddLine(ImVec2(p.x-S(16),p.y+S(56)),ImVec2(p.x+w+S(16),p.y+S(56)),Line,S(1));
  for(int c=0;c<2;++c){
   ImGui::SetCursorScreenPos(ImVec2(p.x+S(c*(colW+ColumnGap)),p.y+S(75)));
   ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
   std::string cid="col"+std::to_string(c);
   if(ImGui::BeginChild(cid.c_str(),ImVec2(S(colW),S(bodyH)),ImGuiChildFlags_None,ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
    if(c==0&&BindRow("bind","Клавиша модуля",module.bind,capture))app.Changed();
    for(int idx:cols[c])if(SettingRow(module.settings[idx],capture))app.Changed();
    ImGui::Dummy(ImVec2(0,0));
   }
   ImGui::EndChild();
   ImGui::PopStyleVar();
  }
  ImGui::Dummy(ImVec2(0,0));
  FadeWindow(draw,contentOpacity);
 }
 ImGui::EndChild();
 SetScope("");
 ImGui::PopStyleVar(2);ImGui::PopStyleColor();ImGui::PopID();
}

void DrawVisuals(){
 Client::App& app=Client::State();
 float scale=MenuUi::Scale>1e-3f?MenuUi::Scale:1.f;
 if(visualSection==0){
  Client::Module& module=app.Get("esp");
  float columnWidth=(ContentW-ColumnGap)*.5f;
  ContentArea("##vanish_visuals_esp_left",ContentX,ContentY,columnWidth,ContentH,true,[&]{
   float colW=ImGui::GetContentRegionAvail().x/scale;
   float cardHeight=ModuleCardHeight(module);
   ImGui::SetCursorPos(ImVec2(0,0));
   ModuleCard(module,colW,cardHeight);
   ImGui::SetCursorPos(ImVec2(0,S(cardHeight+14)));
   ImGui::Dummy(ImVec2(1,S(1)));
  });
  ContentArea("##vanish_visuals_esp_preview",ContentX+columnWidth+ColumnGap,ContentY,columnWidth,ContentH,false,[&]{
   float colW=ImGui::GetContentRegionAvail().x/scale;
   ImGui::SetCursorPos(ImVec2(0,0));
   PreviewCard(module,colW,645.f);
  });
 }else if(visualSection==1){
  ContentArea("##vanish_visuals",ContentX,ContentY,ContentW,ContentH,true,[&]{
   float avail=ImGui::GetContentRegionAvail().x/scale;
   float columnWidth=(avail-ColumnGap)*.5f;
   Client::Module& wm=app.Get("watermark");
   Client::Module& kb=app.Get("keybinds");
   float h0=ModuleCardHeight(wm),h1=ModuleCardHeight(kb);
   ImGui::SetCursorPos(ImVec2(0,0));
   ModuleCard(wm,columnWidth);
   ImGui::SetCursorPos(ImVec2(S(columnWidth+ColumnGap),0));
   ModuleCard(kb,columnWidth);
   ImGui::SetCursorPos(ImVec2(0,S(ImMax(h0,h1)+14)));
   ImGui::Dummy(ImVec2(1,S(1)));
  });
 }else{
  ContentArea("##vanish_visuals",ContentX,ContentY,ContentW,ContentH,true,[&]{
   float avail=ImGui::GetContentRegionAvail().x/scale;
   ImGui::SetCursorPos(ImVec2(0,0));
   Card("empty",avail,"Пусто","В этой категории пока нет доступных модулей.",CardChrome+24+CardBottom,[&]{});
  });
 }
}

int TabForModule(const Client::Module& module){
 if(module.category=="combat")return TabCombat;
 if(module.category=="visuals")return TabVisuals;
 if(module.category=="configs")return TabConfigs;
 return TabMisc;
}
int SectionForModule(const Client::Module& module){
 if(module.category=="visuals"){
  if(module.id=="esp")return 0;
  if(module.id=="watermark"||module.id=="keybinds")return 1;
  return 0;
 }
 if(module.category=="movement")return 0;
 if(module.category=="misc")return 1;
 return 0;
}
void BuildSearchIndex(){
 searchIndex.clear();
 Client::App& app=Client::State();
 for(auto& module:app.modules){
  if(Client::HiddenFromGui(module))continue;
  int target=TabForModule(module);
  std::string haystack=Lower(module.label+" "+module.description+" "+module.id+" "+tabNames[target]);
  for(auto& setting:module.settings)haystack+=" "+Lower(setting.label);
  searchIndex.push_back({module.id,module.label,tabNames[target],haystack,target,SectionForModule(module)});
 }
 searchLastQuery.clear();
}
void RefreshSearch(bool force=false){
 std::string query=Lower(searchQuery);
 if(!force&&query==searchLastQuery)return;
 searchLastQuery=query;searchResults.clear();
 for(int i=0;i<(int)searchIndex.size();++i)if(query.empty()||searchIndex[i].haystack.find(query)!=std::string::npos)searchResults.push_back(i);
 searchSelected=0;
}
void OpenSearch(){
 searchOpen=true;searchFocus=true;searchJustOpened=true;
 BuildSearchIndex();RefreshSearch(true);
}
void CloseSearch(){
 searchOpen=false;searchFocus=false;searchQuery[0]=0;
 searchLastQuery.clear();searchResults.clear();searchSelected=0;
}
void ActivateSearch(int result){
 if(result<0||result>=(int)searchResults.size())return;
 const SearchEntry& entry=searchIndex[searchResults[result]];
 tab=entry.tab;
 if(entry.tab==TabVisuals)visualSection=entry.section;
 if(entry.tab==TabMisc)miscSection=entry.section;
 contentMotion=Transition{};
 CloseSearch();
}

void DrawSearch(){
 Client::App& app=Client::State();
 ImGuiIO& io=ImGui::GetIO();
 ImVec2 size(S(540),S(430));
 ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x*.5f,io.DisplaySize.y*.5f),ImGuiCond_Always,ImVec2(.5f,.5f));
 ImGui::SetNextWindowSize(size,ImGuiCond_Always);
 if(searchFocus)ImGui::SetNextWindowFocus();
 int guiStyle=std::get<Client::Choice>(app.Option("gui_style").value).selected;
 float guiOp=guiStyle==0?1.f:(guiStyle==1?0.90f:std::clamp(std::get<float>(app.Option("gui_opacity").value),0.35f,1.f));
 auto panelC=std::get<std::array<float,4>>(app.Option("panel_color").value);
 auto ac=std::get<std::array<float,4>>(app.Option("accent").value);
 auto borderC=std::get<std::array<float,4>>(app.Option("border_color").value);
 float borderTh=std::clamp(std::get<float>(app.Option("border_thickness").value),0.5f,3.f);
 ImVec4 winBg=(guiStyle==2||guiStyle==3)?ImVec4(0,0,0,0):ImVec4(panelC[0],panelC[1],panelC[2],guiOp);
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,S(20));
 ImGui::PushStyleColor(ImGuiCol_WindowBg,winBg);
 bool open=true;
 SetScope("");
 if(ImGui::Begin("##vanish_search",&open,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
  ImVec2 p=ImGui::GetWindowPos();ImDrawList* draw=ImGui::GetWindowDrawList();
  if(guiStyle==2||guiStyle==3){
   ProfileShaders::ShaderCall gc{};
   gc.kind=3;gc.mode=guiStyle-1;gc.time=(float)ImGui::GetTime();
   gc.rectMin=p;gc.rectMax=ImVec2(p.x+size.x,p.y+size.y);gc.displaySize=io.DisplaySize;
   gc.radius=S(20);
   gc.accent[0]=ac[0];gc.accent[1]=ac[1];gc.accent[2]=ac[2];
   gc.tint[0]=panelC[0];gc.tint[1]=panelC[1];gc.tint[2]=panelC[2];gc.tint[3]=guiOp;
   ProfileShaders::Enqueue(draw,gc);
  }
  ImU32 borderCol=IM_COL32((int)(borderC[0]*255),(int)(borderC[1]*255),(int)(borderC[2]*255),(int)(borderC[3]*255));
  draw->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),borderCol,S(20),0,S(borderTh));
  Remember("search.window",p,ImVec2(p.x+size.x,p.y+size.y));
  SetScope("search");
  ImVec2 hp(p.x+S(16),p.y+S(16)),hs(size.x-S(32),S(50));
  draw->AddRectFilled(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Panel,S(14));
  draw->AddRect(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Line,S(14));
  DrawIcon(draw,ImVec2(hp.x+S(26),hp.y+S(25)),IconSearch,Accent,S(20));
  ImGui::SetCursorScreenPos(ImVec2(hp.x+S(46),hp.y+S(8)));
  ImGui::PushFont(FontFor(18),S(18));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(S(8),S(7)));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,S(8));
  ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(0,0,0,0));
  if(searchFocus){ImGui::SetKeyboardFocusHere();searchFocus=false;}
  ImGui::SetNextItemWidth(hs.x-S(116));
  ImGui::InputTextWithHint("##search_query","Поиск модулей и настроек...",searchQuery,sizeof(searchQuery));
  ImVec2 inMin=ImGui::GetItemRectMin(),inMax=ImGui::GetItemRectMax();
  Remember("query",inMin,inMax);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  ImGui::PopFont();
  Keycap(ImVec2(hp.x+hs.x-S(60),hp.y+S(14)),ImVec2(S(46),S(22)),"ESC");
  RefreshSearch();
  if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)){CloseSearch();open=false;}
  int count=(int)searchResults.size();
  if(count>0){
   if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,false))searchSelected=std::min(count-1,searchSelected+1);
   if(ImGui::IsKeyPressed(ImGuiKey_UpArrow,false))searchSelected=std::max(0,searchSelected-1);
   if(ImGui::IsKeyPressed(ImGuiKey_Enter,false)||ImGui::IsKeyPressed(ImGuiKey_KeypadEnter,false)){ActivateSearch(searchSelected);open=false;}
  }
  float listTop=S(78),footerH=S(46),listH=size.y-listTop-footerH-S(8);
  if(open){
   ImVec2 listPos(p.x+S(16),p.y+listTop);
   float rowWidth=size.x-S(32);
   draw->AddRectFilled(listPos,ImVec2(listPos.x+rowWidth,listPos.y+listH),Panel,S(14));
   draw->AddRect(listPos,ImVec2(listPos.x+rowWidth,listPos.y+listH),Line,S(14));
   ImGui::SetCursorScreenPos(ImVec2(listPos.x+S(6),listPos.y+S(6)));
   ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(0,0,0,0));
   ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,S(4));
   if(ImGui::BeginChild("##search_list",ImVec2(rowWidth-S(12),listH-S(12)),false,0)){
    ImDrawList* cdraw=ImGui::GetWindowDrawList();
    float innerW=rowWidth-S(22);
    if(count==0){
     ImVec2 cp=ImGui::GetCursorScreenPos();
     LabelCentered(ImVec2(cp.x+innerW*.5f,cp.y+(listH-S(12))*.45f),searchQuery[0]?"Ничего не найдено":"Начните вводить название...",Muted,17);
    }else{
     ImGui::PushFont(FontFor(17),S(17));
     for(int i=0;i<count;++i){
      const SearchEntry& entry=searchIndex[searchResults[i]];
      ImGui::PushID(entry.id.c_str());
      ImVec2 rp=ImGui::GetCursorScreenPos();
      bool clicked=ImGui::InvisibleButton("##result",ImVec2(innerW,S(38)));
      bool hovered=ImGui::IsItemHovered();
      if(hovered&&searchSelected!=i)searchSelected=i;
      bool selected=searchSelected==i;
      if(selected||hovered){
       cdraw->AddRectFilled(rp,ImVec2(rp.x+innerW,rp.y+S(38)),selected?Fade(Accent,.18f):Raised,S(10));
       if(selected)cdraw->AddRect(rp,ImVec2(rp.x+innerW,rp.y+S(38)),Fade(Accent,.45f),S(10),0,S(1));
      }
      if(selected)cdraw->AddRectFilled(ImVec2(rp.x+S(4),rp.y+S(9)),ImVec2(rp.x+S(7),rp.y+S(29)),Accent,S(2));
      LabelClipped(ImVec2(rp.x+S(16),rp.y+S(10)),entry.label.c_str(),selected?White:Text,17,innerW-S(120));
      float metaW=TextSize(entry.meta.c_str(),12).x;
      ImVec2 mp(rp.x+innerW-metaW-S(20),rp.y+S(9));
      ImVec2 ms(metaW+S(14),S(20));
      cdraw->AddRectFilled(mp,ImVec2(mp.x+ms.x,mp.y+ms.y),Raised,S(6));
      Label(ImVec2(mp.x+S(7),mp.y+S(3)),entry.meta.c_str(),selected?White:Muted,12);
      Remember(entry.id.c_str(),rp,ImVec2(rp.x+innerW,rp.y+S(38)));
      if(clicked){ActivateSearch(i);open=false;ImGui::PopFont();ImGui::PopID();break;}
      ImGui::PopID();
     }
     if(open)ImGui::PopFont();
    }
   }
   ImGui::EndChild();
   ImGui::PopStyleVar();
   ImGui::PopStyleColor();
  }
  if(open){
   ImVec2 fp(p.x+S(16),p.y+size.y-footerH);
   ImVec2 fs(size.x-S(32),S(34));
   draw->AddRectFilled(fp,ImVec2(fp.x+fs.x,fp.y+fs.y),Panel,S(10));
   draw->AddRect(fp,ImVec2(fp.x+fs.x,fp.y+fs.y),Line,S(10));
   LabelClipped(ImVec2(fp.x+S(12),fp.y+S(10)),"↑↓ выбор   ·   Enter открыть   ·   Esc закрыть",Muted,13,fs.x-S(90));
   Keycap(ImVec2(fp.x+fs.x-S(62),fp.y+S(6)),ImVec2(S(52),S(22)),"ALT+T");
  }
  searchHovered=ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows|ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  SetScope("");
 }else open=false;
 ImGui::End();
 ImGui::PopStyleColor();ImGui::PopStyleVar(2);
 if(!open&&searchOpen)CloseSearch();
}

void DragBar(ImVec2 hp){
 ImGui::SetCursorScreenPos(hp);
 ImGui::InvisibleButton("##menu_drag",ImVec2(S(958),S(52)));
 Remember("main.drag",hp,ImVec2(hp.x+S(958),hp.y+S(52)));
 if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(0)){menuPosition.x+=ImGui::GetIO().MouseDelta.x;menuPosition.y+=ImGui::GetIO().MouseDelta.y;layoutDirty=true;}
 if(ImGui::IsItemDeactivated())SaveLayout();
}

void DrawDock(ImVec2 p,ImDrawList* draw){
 ImGuiIO& io=ImGui::GetIO();
 if(!navInit){for(int i=0;i<TabCount;++i)navWeights[i]=tab==i?1.f:0.f;navInit=true;}
 const float gap=2.f,inactive=48.f;
 float widths[TabCount]{};
 float dockWidth=10.f+9.f;
 for(int i=0;i<TabCount;++i){
  const char* caption=i==TabProfile?"Профиль":tabNames[i];
  float expanded=TextSize(caption,22).x/(MenuUi::Scale>1e-3f?MenuUi::Scale:1.f)+28.f+40.f;
  float target=tab==i?1.f:0.f;
  float& weight=navWeights[i];
  weight+=(target-weight)*(1.f-std::exp(-std::min(std::clamp(io.DeltaTime,0.f,.1f),.1f)/.05f));
  if(std::abs(weight-target)<.001f)weight=target;
  widths[i]=inactive+(expanded-inactive)*weight;
  dockWidth+=widths[i]+gap;
 }
 dockWidth-=gap;
 ImVec2 dock(p.x+S((MainW-dockWidth)/2.f),p.y+S(745));
 draw->AddRectFilled(dock,ImVec2(dock.x+S(dockWidth),dock.y+S(42)),Panel,S(12));
 draw->AddRect(dock,ImVec2(dock.x+S(dockWidth),dock.y+S(42)),Line,S(12));
 float x=dock.x+S(4);
 for(int i=0;i<4;++i){
  std::string id="nav."+std::to_string(i);
  if(Chip(id.c_str(),tabNames[i],ImVec2(x,dock.y+S(4)),ImVec2(S(widths[i]),S(34)),tab==i,tabIcons[i],true,navWeights[i])){tab=i;capture=nullptr;}
  x+=S(widths[i])+S(gap);
 }
 draw->AddLine(ImVec2(x+S(4),dock.y+S(8)),ImVec2(x+S(4),dock.y+S(34)),Line,S(2));
 x+=S(9);
 if(Chip("nav.panel","Профиль",ImVec2(x,dock.y+S(4)),ImVec2(S(widths[TabProfile]),S(34)),tab==TabProfile,IconSiren,true,navWeights[TabProfile])){tab=TabProfile;capture=nullptr;}
}

void SearchChip(ImVec2 p){
 ImVec2 size(S(172),S(42));
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton("##search_open",size);
 Remember("search.open",p,ImVec2(p.x+size.x,p.y+size.y));
 bool hovered=ImGui::IsItemHovered();
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),hovered?Raised:Panel,10);
 ImGui::GetWindowDrawList()->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),hovered?Mix(Line,Muted,.5f):Line,S(10),0,S(1));
 Keycap(ImVec2(p.x+S(8),p.y+S(11)),ImVec2(S(48),S(20)),"ALT+T");
 DrawIcon(ImGui::GetWindowDrawList(),ImVec2(p.x+S(68),p.y+S(21)),IconSearch,Muted,S(15));
 Label(ImVec2(p.x+S(82),p.y+S(13)),"Поиск",Text,16);
 if(clicked){if(searchOpen)CloseSearch();else OpenSearch();}
}

void DrawMain(){
 ImGuiIO& io=ImGui::GetIO();
 ImVec2 size(S(MainW),S(MainH));
 menuPosition=ClampPoint(menuPosition,size);
 ImGui::SetNextWindowPos(menuPosition,ImGuiCond_Always);
 ImGui::SetNextWindowSize(size,ImGuiCond_Always);
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
 bool open=ImGui::Begin("##vanish_menu",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoMove);
 ImGui::PopStyleVar();
 if(!open){ImGui::End();return;}
 ImVec2 p=ImGui::GetWindowPos();ImDrawList* draw=ImGui::GetWindowDrawList();
 Client::App& app=Client::State();
 int guiStyle=std::get<Client::Choice>(app.Option("gui_style").value).selected;
 if(guiStyle==2||guiStyle==3){
  auto panelC=std::get<std::array<float,4>>(app.Option("panel_color").value);
  auto ac=std::get<std::array<float,4>>(app.Option("accent").value);
  float guiOp=std::clamp(std::get<float>(app.Option("gui_opacity").value),0.35f,1.f);
  ProfileShaders::ShaderCall gc{};
  gc.kind=3;gc.mode=guiStyle-1;gc.time=(float)ImGui::GetTime();
  gc.rectMin=p;gc.rectMax=ImVec2(p.x+size.x,p.y+size.y);gc.displaySize=io.DisplaySize;
  gc.radius=S(24);
  gc.accent[0]=ac[0];gc.accent[1]=ac[1];gc.accent[2]=ac[2];
  gc.tint[0]=panelC[0];gc.tint[1]=panelC[1];gc.tint[2]=panelC[2];gc.tint[3]=guiOp;
  ProfileShaders::Enqueue(draw,gc);
 }
 auto borderC=std::get<std::array<float,4>>(app.Option("border_color").value);
 float borderTh=std::clamp(std::get<float>(app.Option("border_thickness").value),0.5f,3.f);
 ImU32 borderCol=IM_COL32((int)(borderC[0]*255),(int)(borderC[1]*255),(int)(borderC[2]*255),(int)(borderC[3]*255));
 draw->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),borderCol,S(24),0,S(borderTh));
 SetScope("");
 Remember("window.main",p,ImVec2(p.x+size.x,p.y+size.y));
 float motionMs=std::get<float>(Client::State().Option("animation").value);
 int motionKey=tab==TabVisuals?100+visualSection:(tab==TabMisc?200+miscSection:tab);
 AdvanceTransition(contentMotion,motionKey,io.DeltaTime,motionMs/1000.f);
 contentOpacity=contentMotion.opacity;contentOffset=contentMotion.offset;

 if(tab==TabVisuals||tab==TabMisc){
  ImVec2 hp(p.x+S(16),p.y+S(16)),hs(S(958),S(52));
  draw->AddRectFilled(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Panel,S(14));
  draw->AddRect(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Line,S(14));
  static const char* const visSections[5]={"ESP","Interface","World","Hands","Client"};
  static const char* const miscSections[2]={"Movement","Other"};
  const int count=tab==TabVisuals?5:2;
  int& activeSec=tab==TabVisuals?visualSection:miscSection;
  const char* const* secNames=tab==TabVisuals?visSections:miscSections;
  const float pad=6.f,gap=6.f;
  float cellW=(958.f-pad*2.f-gap*(count-1))/(float)count;
  for(int i=0;i<count;++i){
   char id[32];std::snprintf(id,sizeof(id),tab==TabVisuals?"visual.tab.%d":"misc.tab.%d",i);
   ImVec2 sp(hp.x+S(pad+i*(cellW+gap)),hp.y+S(6));
   ImVec2 sz(S(cellW),S(40));
   ImGui::SetCursorScreenPos(sp);
   if(ImGui::InvisibleButton(id,sz)){activeSec=i;capture=nullptr;}
   Remember(id,sp,ImVec2(sp.x+sz.x,sp.y+sz.y));
   bool sel=activeSec==i,hov=ImGui::IsItemHovered();
   if(sel){
    Rect(sp,ImVec2(sp.x+sz.x,sp.y+sz.y),Raised,10);
    draw->AddRect(sp,ImVec2(sp.x+sz.x,sp.y+sz.y),Line,S(10),0,S(1));
   }else if(hov){
    Rect(sp,ImVec2(sp.x+sz.x,sp.y+sz.y),Fade(Raised,.45f),10);
   }
   LabelCentered(ImVec2(sp.x+sz.x*.5f,sp.y+sz.y*.5f),secNames[i],sel?White:Muted,18);
  }
 }else if(tab!=TabProfile){
  ImVec2 hp(p.x+S(16),p.y+S(16)),hs(S(958),S(52));
  draw->AddRectFilled(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Panel,S(14));
  draw->AddRect(hp,ImVec2(hp.x+hs.x,hp.y+hs.y),Line,S(14));
  DrawIcon(draw,ImVec2(hp.x+S(30),hp.y+S(26)),tabIcons[tab],White,S(22));
  LabelClipped(ImVec2(hp.x+S(52),hp.y+S(13)),tabNames[tab],White,22,hs.x-S(160));
  Keycap(ImVec2(hp.x+hs.x-S(68),hp.y+S(15)),ImVec2(S(50),S(22)),"RALT");
  DragBar(hp);
 }else{
  DragBar(ImVec2(p.x+S(16),p.y+S(16)));
 }

 if(tab==TabCombat)DrawModules({"combat"});
 else if(tab==TabVisuals)DrawVisuals();
 else if(tab==TabMisc)DrawModules(miscSection==0?std::initializer_list<const char*>{"movement"}:std::initializer_list<const char*>{"misc"});
 else if(tab==TabConfigs)DrawConfigs();
 else DrawProfilePage();
 contentOpacity=1.f;contentOffset=0.f;

 DrawDock(p,draw);
 {
  ImVec2 bp(p.x+S(16),p.y+S(745));
  float ew=TextSize("Evalate",20).x,bw=TextSize("Beta",16).x;
  float padL=S(12),logoSz=S(20),gap1=S(8),gap2=S(6),padR=S(14);
  ImVec2 bs(padL+logoSz+gap1+ew+gap2+bw+padR,S(42));
  Rect(bp,ImVec2(bp.x+bs.x,bp.y+bs.y),Panel,12);
  draw->AddRect(bp,ImVec2(bp.x+bs.x,bp.y+bs.y),Line,S(12),0,S(1));
  float lx=bp.x+padL,cy=bp.y+bs.y*.5f;
  if(texturesRegistered&&logoTex.GetTexID()!=ImTextureID_Invalid){
   draw->AddImage(logoTex.GetTexRef(),ImVec2(lx,cy-logoSz*.5f),ImVec2(lx+logoSz,cy+logoSz*.5f),ImVec2(0,0),ImVec2(1,1),White);
  }else{
   DrawIcon(draw,ImVec2(lx+logoSz*.5f,cy),IconSparkle,White,logoSz);
  }
  float eh=TextSize("Evalate",20).y,bh=TextSize("Beta",16).y;
  Label(ImVec2(lx+logoSz+gap1,cy-eh*.5f),"Evalate",White,20);
  Label(ImVec2(lx+logoSz+gap1+ew+gap2,cy-bh*.5f+S(1)),"Beta",Muted,16);
 }
 if(ImGui::GetTime()<messageTime+5.f&&!message.empty()){
  LabelClipped(ImVec2(p.x+S(172),p.y+S(758)),message.c_str(),Muted,14,S(200));
 }
 SearchChip(ImVec2(p.x+S(802),p.y+S(745)));
 ImGui::Dummy(ImVec2(0,0));
 if(searchOpen){
  DrawSearch();
  if(!searchJustOpened&&ImGui::IsMouseClicked(0)&&!searchHovered){
   ImVec2 chipMin(p.x+S(802),p.y+S(745)),chipMax(chipMin.x+S(172),chipMin.y+S(42));
   if(!ImGui::IsMouseHoveringRect(chipMin,chipMax,false))CloseSearch();
  }
  searchJustOpened=false;
 }
 ImGui::End();
 int hatMode=std::get<Client::Choice>(Client::State().Option("corner_hat").value).selected;
 if(hatMode>0)DrawCornerHat(ImGui::GetForegroundDrawList(),p,size,hatMode);
}
}

void Menu::Init(int defaultScale){
 ImGuiIO& io=ImGui::GetIO();
 io.IniFilename=nullptr;

 previewScale=defaultScale>100?defaultScale/100.f:0.f;
 ImFontConfig config;config.FontDataOwnedByAtlas=false;
 const ImWchar* ranges=io.Fonts->GetGlyphRangesCyrillic();
 ImFont* regular=io.Fonts->AddFontFromMemoryTTF((void*)vanish_inter_regular,(int)sizeof(vanish_inter_regular),18.f,&config,ranges);
 ImFont* medium=io.Fonts->AddFontFromMemoryTTF((void*)vanish_inter_medium,(int)sizeof(vanish_inter_medium),20.f,&config,ranges);
 ImFont* semibold=io.Fonts->AddFontFromMemoryTTF((void*)vanish_inter_semibold,(int)sizeof(vanish_inter_semibold),24.f,&config,ranges);
 if(!regular)regular=io.Fonts->AddFontDefault();
 io.FontDefault=regular;
 MenuUi::SetFonts(regular,medium?medium:regular,semibold?semibold:regular);
 MenuUi::LoadIcons();
 InitProfileTextures();
 MenuUi::Scale=1.f;
 MenuUi::SetAccent(std::array<float,4>{62/255.f,69/255.f,247/255.f,1.f});
 Client::App& app=Client::State();
 app.LoadStartup();app.SetRuntime(true);
 std::string savedAv=std::get<std::string>(app.Option("profile_avatar").value);
 if(!savedAv.empty())ApplyProfileImageFromPath(true,WidenUtf8(savedAv));
 std::string savedBn=std::get<std::string>(app.Option("profile_banner").value);
 if(!savedBn.empty())ApplyProfileImageFromPath(false,WidenUtf8(savedBn));
 profileName=app.Profile();friendName.clear();
 visible=true;safe=false;
 tab=TabCombat;visualSection=0;miscSection=0;layoutDirty=false;
 menuPosition=ImVec2(DefaultMenuX,DefaultMenuY);
 pendingMenu=ImVec2(DefaultMenuX,DefaultMenuY);
 hasPendingLayout=true;LoadLayout();
 message.clear();messageTime=0;capture=nullptr;
 navInit=false;for(int i=0;i<TabCount;++i)navWeights[i]=i==TabCombat?1.f:0.f;
 contentMotion=Transition{};contentOpacity=1.f;contentOffset=0.f;
 CloseSearch();searchJustOpened=false;searchHovered=false;
 keybindLines.clear();keybindBuilt=-1;
 for(float& sample:samples)sample=0;sampleIndex=0;
}

void Menu::Frame(){
 Client::App& app=Client::State();
 ImGuiIO& io=ImGui::GetIO();
 ImVec2 size=io.DisplaySize;
 if(!std::isfinite(size.x)||!std::isfinite(size.y)||size.x<64||size.y<64){app.Tick();return;}
 float appScale=std::clamp(std::get<float>(app.Option("scale").value),.5f,2.f);
 float wanted=std::max(appScale,previewScale);
 float fit=std::min(size.x/FitW,size.y/FitH);
 MenuUi::Scale=std::max(.25f,std::min(wanted,fit));
 MenuUi::SetAccent(std::get<std::array<float,4>>(app.Option("accent").value));
 if(hasPendingLayout){
  menuPosition=ImVec2(pendingMenu.x*MenuUi::Scale,pendingMenu.y*MenuUi::Scale);
  hasPendingLayout=false;
 }
 Style();
 MenuUi::BeginFrame(false);
 ProfileShaders::BeginFrame();
 float delta=std::isfinite(io.DeltaTime)?std::clamp(io.DeltaTime,0.f,.1f):0.f;
 samples[sampleIndex]=delta*1000.f;sampleIndex=(sampleIndex+1)%120;
 if(!safe&&!screenOpen&&visible&&io.KeyAlt&&ImGui::IsKeyPressed(ImGuiKey_T,false)){
  if(searchOpen)CloseSearch();else OpenSearch();
 }
 Hotkeys();
 if(!safe&&!screenOpen){
  Hud();
  if(visible){
   ImDrawList* bg=ImGui::GetBackgroundDrawList();
   bg->AddRectFilled(ImVec2(0,0),size,IM_COL32(0,0,0,64));
   int bgMode=std::get<Client::Choice>(app.Option("bg_effect").value).selected;
   if(bgMode>0){
    DrawBackgroundParticles(bg,size,bgMode,delta,MenuUi::Accent);
   }
   DrawMain();
  }
 }
 app.Tick();
}

void Menu::Shutdown(){
 SaveLayout();
 Client::App& app=Client::State();
 app.SetRuntime(false);
 if(app.Dirty()&&std::get<bool>(app.Option("autosave").value))app.Save(app.Profile());
 Client::FlushWrites();
 capture=nullptr;visible=false;CloseSearch();
 MenuUi::SetFonts(nullptr,nullptr,nullptr);
 MenuUi::FreeIcons();
 ProfileShaders::Shutdown();
 ShutdownProfileTextures();
}

void Menu::SetInGame(bool enabled){
 (void)enabled;
 visible=false;capture=nullptr;CloseSearch();
}
void Menu::SetScreenOpen(bool open){
 screenOpen=open;
 if(open){visible=false;capture=nullptr;CloseSearch();}
}
bool Menu::IsVisible(){return visible;}
void Menu::SetVisible(bool enabled){
 visible=enabled;
 if(!enabled){capture=nullptr;CloseSearch();}
}
void Menu::ToggleHud(){
 Client::App& app=Client::State();
 Client::Module& wm=app.Get("watermark");
 Client::Module& kb=app.Get("keybinds");
 bool next=!(wm.enabled||kb.enabled);
 app.SetEnabled(wm,next);
 app.SetEnabled(kb,next);
}
bool Menu::SafeMode(){return safe;}
void Menu::SetSafeMode(bool enabled){
 safe=enabled;visible=!enabled;capture=nullptr;
 if(!visible)CloseSearch();
}
void Menu::SetUnhookHandler(void (*handler)()){unhookHandler=handler;}
void Menu::ClearColor(float* rgb){rgb[0]=rgb[1]=rgb[2]=.025f;}
void Menu::RequiredSize(int scale,float* w,float* h){float s=scale/100.f;*w=FitW*s;*h=FitH*s;}
void Menu::SetWindowPositions(float x,float y){
 menuPosition=ImVec2(x,y);hasPendingLayout=false;
}
void Menu::DebugOpen(int what){
 visible=true;
 CloseSearch();
 contentMotion=Transition{};
 if(what==0){tab=TabCombat;return;}
 if(what>=1&&what<=4){tab=TabCombat;return;}
 if(what==5){tab=TabVisuals;visualSection=0;return;}
 if(what==6){tab=TabConfigs;return;}
 if(what==7){tab=TabProfile;return;}
 if(what==8){tab=TabCombat;return;}
}
void Menu::DebugVisual(int section){
 visible=true;
 CloseSearch();
 contentMotion=Transition{};
 tab=TabVisuals;visualSection=std::clamp(section,0,4);
}
void Menu::DebugSearch(const char* query){
 visible=true;
 OpenSearch();
 if(query&&*query){std::snprintf(searchQuery,sizeof(searchQuery),"%s",query);RefreshSearch(true);}
}
