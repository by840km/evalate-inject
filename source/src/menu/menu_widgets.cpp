#define IMGUI_DEFINE_MATH_OPERATORS
#include "menu_widgets.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace MenuUi {
namespace {
ImFont* regularFont=nullptr;
ImFont* mediumFont=nullptr;
ImFont* semiboldFont=nullptr;
ImTextureData* steveTexPtr=nullptr;
ImTextureData* armorTexPtr=nullptr;
bool recordingRequested=false;
bool recordHits=false;
std::string hitScope;
std::unordered_map<std::string,ImVec4> hits;

ImU32 WithAlpha(ImU32 color,float alpha){
 return (color&~IM_COL32_A_MASK)|(ImU32(float((color>>IM_COL32_A_SHIFT)&255)*std::clamp(alpha,0.f,1.f))<<IM_COL32_A_SHIFT);
}
void RememberRect(const char* key,ImVec2 a,ImVec2 b){
 if(!recordHits||!key||!*key)return;
 std::string name=hitScope.empty()?std::string(key):hitScope+"."+key;
 hits[name]=ImVec4(a.x,a.y,b.x,b.y);
}

void RowLabel(ImVec2 p,const char* text,ImU32 color,float size,float maxWidth){
 if(maxWidth<=0)return;
 LabelClipped(p,text,color,size,maxWidth);
}
}

float Scale=1.f;
ImU32 Base=IM_COL32(20,20,20,255),Panel=IM_COL32(21,21,21,255),Raised=IM_COL32(23,23,23,255),Line=IM_COL32(38,38,38,255);
ImU32 Field=IM_COL32(22,22,22,255),FieldHover=IM_COL32(28,28,28,255);
ImU32 Accent=IM_COL32(62,69,247,255),AccentBright=IM_COL32(87,92,255,255),AccentEdge=IM_COL32(91,96,255,255),AccentInk=IM_COL32(245,245,247,255);

void SetThemeColors(const std::array<float,4>& panel,const std::array<float,4>& border,float cardAlpha){
 auto clampU8=[](float v){return (int)std::clamp(v*255.f+.5f,0.f,255.f);};
 int r=clampU8(panel[0]),g=clampU8(panel[1]),b=clampU8(panel[2]);
 int aBase=clampU8(cardAlpha*panel[3]);
 int aPanel=clampU8(cardAlpha*0.88f*panel[3]);
 Base=IM_COL32(r,g,b,aBase);
 Panel=IM_COL32(std::min(255,r+2),std::min(255,g+2),std::min(255,b+2),aPanel);
 Raised=IM_COL32(std::min(255,r+5),std::min(255,g+5),std::min(255,b+5),aBase);
 Field=IM_COL32(std::min(255,r+3),std::min(255,g+3),std::min(255,b+3),aBase);
 FieldHover=IM_COL32(std::min(255,r+10),std::min(255,g+10),std::min(255,b+10),aBase);
 Line=IM_COL32(clampU8(border[0]),clampU8(border[1]),clampU8(border[2]),clampU8(border[3]));
}

void SetAccent(const std::array<float,4>& color){
 Accent=IM_COL32((int)(std::clamp(color[0],0.f,1.f)*255+.5f),(int)(std::clamp(color[1],0.f,1.f)*255+.5f),(int)(std::clamp(color[2],0.f,1.f)*255+.5f),255);
 AccentBright=Mix(Accent,White,.25f);
 AccentEdge=Mix(Accent,White,.35f);
 float luminance=.2126f*color[0]+.7152f*color[1]+.0722f*color[2];
 AccentInk=luminance>.6f?Base:White;
}
void SetFonts(ImFont* regular,ImFont* medium,ImFont* semibold){regularFont=regular;mediumFont=medium;semiboldFont=semibold;}
void SetMcTextures(ImTextureData* steve,ImTextureData* armor){steveTexPtr=steve;armorTexPtr=armor;}
bool HasMcTextures(){return steveTexPtr&&armorTexPtr&&steveTexPtr->GetTexID()!=ImTextureID_Invalid&&armorTexPtr->GetTexID()!=ImTextureID_Invalid;}
ImTextureRef SteveTexture(){return steveTexPtr?steveTexPtr->GetTexRef():ImTextureRef();}
ImTextureRef ArmorAtlasTexture(){return armorTexPtr?armorTexPtr->GetTexRef():ImTextureRef();}
ImFont* FontFor(float nominalSize){
 ImFont* font=nominalSize>=24.f?semiboldFont:nominalSize<=18.f?regularFont:mediumFont;
 return font?font:ImGui::GetFont();
}
ImVec2 TextSize(const char* text,float size){return FontFor(size)->CalcTextSizeA(S(size),FLT_MAX,0,text);}
ImU32 Mix(ImU32 a,ImU32 b,float t){return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a),ImGui::ColorConvertU32ToFloat4(b),ImClamp(t,0.f,1.f)));}
ImU32 Fade(ImU32 color,float opacity){return WithAlpha(color,opacity);}
void Label(ImVec2 p,const char* text,ImU32 color,float size){ImGui::GetWindowDrawList()->AddText(FontFor(size),S(size),p,color,text);}
void LabelClipped(ImVec2 p,const char* text,ImU32 color,float size,float maxWidth){
 ImDrawList* draw=ImGui::GetWindowDrawList();
 if(maxWidth<=0||TextSize(text,size).x<=maxWidth){draw->AddText(FontFor(size),S(size),p,color,text);return;}
 draw->PushClipRect(p,ImVec2(p.x+maxWidth,p.y+S(size+5)),true);
 draw->AddText(FontFor(size),S(size),p,color,text);
 draw->PopClipRect();
}
void Rect(ImVec2 a,ImVec2 b,ImU32 color,float radius){ImGui::GetWindowDrawList()->AddRectFilled(a,b,color,S(radius));}
void FadeWindow(ImDrawList* draw,float opacity){
 if(!draw||opacity>=1.f)return;
 for(auto& vertex:draw->VtxBuffer)vertex.col=WithAlpha(vertex.col,opacity);
}

void SetRecording(bool enabled){recordingRequested=enabled;}
void BeginFrame(bool record){recordHits=record||recordingRequested;hits.clear();hitScope.clear();}
void SetScope(const char* scope){hitScope=scope?scope:"";}
void Remember(const char* key,ImVec2 a,ImVec2 b){RememberRect(key,a,b);}
bool Lookup(const char* key,float* x,float* y,float* w,float* h){
 auto found=hits.find(key?key:"");if(found==hits.end())return false;
 const ImVec4& r=found->second;
 if(x)*x=r.x;if(y)*y=r.y;if(w)*w=r.z-r.x;if(h)*h=r.w-r.y;
 return true;
}

bool Chip(const char* id,const char* caption,ImVec2 p,ImVec2 size,bool selected,int icon,bool accent,float reveal){
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton(id,size);
 Remember(id,p,ImVec2(p.x+size.x,p.y+size.y));
 auto* storage=ImGui::GetStateStorage();auto anim=ImGui::GetID(id);
 float a=storage->GetFloat(anim,selected?1.f:0.f);
 a+=(float(selected)-a)*(1.f-std::exp(-std::clamp(ImGui::GetIO().DeltaTime,0.f,.1f)/.055f));
 storage->SetFloat(anim,a);
 float rounding=accent?9.f:12.f;
 bool hovered=ImGui::IsItemHovered();
 ImDrawList* draw=ImGui::GetWindowDrawList();
 if(a>.002f||hovered){
  Rect(p,ImVec2(p.x+size.x,p.y+size.y),Fade(accent?Accent:Raised,a),rounding);
  draw->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),Fade(accent?AccentEdge:Line,a),S(rounding),0,S(1));
  if(hovered&&!selected)Rect(p,ImVec2(p.x+size.x,p.y+size.y),Fade(Raised,.5f*(1.f-a)),rounding);
 }
 float labelW=TextSize(caption,22).x*reveal,gap=S(8)*reveal;
 float x=p.x+(size.x-(icon>=0?S(20)+gap+labelW:labelW))/2;
 if(icon>=0){

  DrawIcon(draw,ImVec2(x+S(10),p.y+size.y/2),icon,selected?AccentInk:Muted,S(20));
  x+=S(20)+gap;
 }
 draw->PushClipRect(p,ImVec2(p.x+size.x,p.y+size.y),true);
 Label(ImVec2(x,p.y+(size.y-S(22))/2),caption,Fade(selected?AccentInk:Muted,reveal),22);
 draw->PopClipRect();
 return clicked;
}

bool ToggleAt(const char* id,bool& value,ImVec2 p,const char* hitKey){
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton(id,ImVec2(S(40),S(23)));
 RememberRect(hitKey?hitKey:id,p,ImVec2(p.x+S(40),p.y+S(23)));
 if(clicked)value=!value;
 auto* storage=ImGui::GetStateStorage();auto key=ImGui::GetItemID();
 float a=storage->GetFloat(key,value?1.f:0.f);
 a+=((value?1.f:0.f)-a)*std::clamp(ImGui::GetIO().DeltaTime,0.f,.1f)*18.f;
 if(a>1.f)a=1.f;
 storage->SetFloat(key,a);
 Rect(p,ImVec2(p.x+S(40),p.y+S(23)),Mix(IM_COL32(36,36,42,255),Accent,a),12);
 ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x+S(11)+S(18)*a,p.y+S(11.5f)),S(8.3f),Mix(IM_COL32(118,118,128,255),AccentInk,a),24);
 return clicked;
}

bool ToggleRow(const char* id,const char* label,bool& value){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;
 LabelClipped(ImVec2(p.x,p.y+S(3)),label,value?Text:Muted,20,ImMax(1.f,w-S(48)));
 ImGui::PushID(id);
 bool changed=ToggleAt("##toggle",value,ImVec2(p.x+w-S(40),p.y),id);
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowToggle)));
 return changed;
}

bool ColorRow(const char* id,const char* label,std::array<float,4>& color){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 LabelClipped(ImVec2(p.x,p.y+S(4)),label,Text,20,ImMax(1.f,w-S(124)));
 float cx=p.x+w-S(116);
 Rect(ImVec2(cx,p.y-S(1)),ImVec2(cx+S(112),p.y+S(28)),Field,14);
 ImGui::GetWindowDrawList()->AddRect(ImVec2(cx,p.y-S(1)),ImVec2(cx+S(112),p.y+S(28)),Line,S(14),0,S(1));
 char hex[16];std::snprintf(hex,sizeof(hex),"# %02X%02X%02X",int(std::clamp(color[0],0.f,1.f)*255),int(std::clamp(color[1],0.f,1.f)*255),int(std::clamp(color[2],0.f,1.f)*255));
 Label(ImVec2(cx+S(9),p.y+S(5)),hex,Text,17);
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(ImVec2(cx+S(88),p.y+S(2)));
 bool clicked=ImGui::InvisibleButton("##color",ImVec2(S(23),S(23)));
 Remember(id,ImVec2(cx+S(86),p.y-S(2)),ImVec2(cx+S(113),p.y+S(28)));
 auto swatch=ImVec2(cx+S(88)+S(11.5f),p.y+S(2)+S(11.5f));
 ImGui::GetWindowDrawList()->AddCircleFilled(swatch,S(11.5f),ImGui::ColorConvertFloat4ToU32(ImVec4(color[0],color[1],color[2],color[3])),24);
 ImGui::GetWindowDrawList()->AddCircle(swatch,S(11.5f),Line,24,S(1));
 if(clicked)ImGui::OpenPopup("picker");
 ImGui::PushFont(FontFor(18),S(18));
 if(ImGui::BeginPopup("picker")){
  std::array<float,4> before=color;
  ImGui::SetNextItemWidth(S(180));
  ImGui::ColorPicker4("##picker",color.data(),
   ImGuiColorEditFlags_NoSidePreview|ImGuiColorEditFlags_NoSmallPreview|
   ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_AlphaBar|
   ImGuiColorEditFlags_AlphaPreviewHalf|ImGuiColorEditFlags_PickerHueBar);
  char infoHex[32];
  std::snprintf(infoHex,sizeof(infoHex),"#%02X%02X%02X%02X  ·  A: %d%%",
   int(std::clamp(color[0],0.f,1.f)*255),int(std::clamp(color[1],0.f,1.f)*255),
   int(std::clamp(color[2],0.f,1.f)*255),int(std::clamp(color[3],0.f,1.f)*255),
   int(std::clamp(color[3],0.f,1.f)*100+.5f));
  ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Muted),"%s",infoHex);
  if(before!=color)changed=true;
  ImGui::EndPopup();
 }
 ImGui::PopFont();
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowColor)));
 return changed;
}

const char* NumberFormat(float minimum,float maximum,float step){
 if(step>=1.f)return "%.0f";
 if(step>=0.1f)return "%.1f";
 if(step>0.f)return "%.2f";
 if(maximum<=1.f)return "%.2f";
 if(maximum>=10.f)return "%.0f";
 return "%.1f";
}

bool SliderRow(const char* id,const char* label,float& value,float minimum,float maximum,float step,const char* format){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 value=std::clamp(value,minimum,maximum);
 char buff[64];std::snprintf(buff,sizeof(buff),format,value);
 float tw=TextSize(buff,17).x;
 float boxLeft=p.x+w-tw-S(16);
 RowLabel(p,label,Text,20,ImMax(1.f,boxLeft-p.x-S(8)));
 Rect(ImVec2(boxLeft,p.y-S(2)),ImVec2(p.x+w,p.y+S(24)),Field,6);
 ImGui::GetWindowDrawList()->AddRect(ImVec2(boxLeft,p.y-S(2)),ImVec2(p.x+w,p.y+S(24)),Line,S(6),0,S(1));
 Label(ImVec2(p.x+w-tw-S(8),p.y+S(1)),buff,Text,17);
 ImVec2 a(p.x,p.y+S(34)),b(p.x+w,p.y+S(44));
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(23)));
 ImGui::PushID(id);
 ImGui::InvisibleButton("##track",ImVec2(w,S(28)));
 Remember(id,ImVec2(p.x,p.y+S(23)),ImVec2(p.x+w,p.y+S(51)));
 float span=maximum-minimum;
 auto quantize=[&](float next){
  if(step>0)next=minimum+std::round((next-minimum)/step)*step;
  return std::clamp(next,minimum,maximum);
 };
 if(ImGui::IsItemActive()&&ImGui::IsMouseDown(0)&&span>0){
  float next=quantize(minimum+span*std::clamp((ImGui::GetIO().MousePos.x-p.x)/w,0.f,1.f));
  if(next!=value){value=next;changed=true;}
 }
 if(ImGui::IsItemFocused()&&span>0){
  float delta=step>0?step:span/100.f;
  if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)){float next=quantize(value-delta);if(next!=value){value=next;changed=true;}}
  if(ImGui::IsKeyPressed(ImGuiKey_RightArrow)){float next=quantize(value+delta);if(next!=value){value=next;changed=true;}}
 }
 ImGui::PopID();
 float f=span>0?std::clamp((value-minimum)/span,0.f,1.f):0.f;
 Rect(a,b,Raised,5);
 ImVec2 end(p.x+w*f,b.y);
 Rect(a,end,Accent,5);
 ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(end.x,(a.y+b.y)/2),S(8),AccentBright,24);
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowSlider)));
 return changed;
}

bool RangeRow(const char* id,const char* label,Client::Range& range,float minimum,float maximum,float step){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 range.minimum=std::clamp(range.minimum,minimum,maximum);
 range.maximum=std::clamp(range.maximum,range.minimum,maximum);
 const char* format=step>=1.f?"%.0f - %.0f":step>=0.1f?"%.1f - %.1f":"%.2f - %.2f";
 char buff[96];std::snprintf(buff,sizeof(buff),format,range.minimum,range.maximum);
 float tw=TextSize(buff,17).x;
 float boxLeft=p.x+w-tw-S(16);
 RowLabel(p,label,Text,20,ImMax(1.f,boxLeft-p.x-S(8)));
 Rect(ImVec2(boxLeft,p.y-S(2)),ImVec2(p.x+w,p.y+S(24)),Field,6);
 ImGui::GetWindowDrawList()->AddRect(ImVec2(boxLeft,p.y-S(2)),ImVec2(p.x+w,p.y+S(24)),Line,S(6),0,S(1));
 Label(ImVec2(p.x+w-tw-S(8),p.y+S(1)),buff,Text,17);
 ImVec2 a(p.x,p.y+S(34)),b(p.x+w,p.y+S(44));
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(23)));
 ImGui::PushID(id);
 ImGui::InvisibleButton("##track",ImVec2(w,S(28)));
 Remember(id,ImVec2(p.x,p.y+S(23)),ImVec2(p.x+w,p.y+S(51)));
 ImGuiID item=ImGui::GetItemID();auto* storage=ImGui::GetStateStorage();float span=maximum-minimum;
 auto quantize=[&](float next){
  if(step>0)next=minimum+std::round((next-minimum)/step)*step;
  return std::clamp(next,minimum,maximum);
 };
 if(ImGui::IsItemActivated()&&span>0){
  float t=std::clamp((ImGui::GetIO().MousePos.x-p.x)/w,0.f,1.f);
  float low=std::clamp((range.minimum-minimum)/span,0.f,1.f),high=std::clamp((range.maximum-minimum)/span,0.f,1.f);
  storage->SetInt(item,std::abs(t-high)<=std::abs(t-low)?1:0);
 }
 if(ImGui::IsItemActive()&&ImGui::IsMouseDown(0)&&span>0){
  float next=quantize(minimum+span*std::clamp((ImGui::GetIO().MousePos.x-p.x)/w,0.f,1.f));
  if(storage->GetInt(item,0)!=0){
   next=std::clamp(next,range.minimum,maximum);
   if(next!=range.maximum){range.maximum=next;changed=true;}
  }else{
   next=std::clamp(next,minimum,range.maximum);
   if(next!=range.minimum){range.minimum=next;changed=true;}
  }
 }
 ImGui::PopID();
 float f0=span>0?std::clamp((range.minimum-minimum)/span,0.f,1.f):0.f;
 float f1=span>0?std::clamp((range.maximum-minimum)/span,0.f,1.f):f0;
 Rect(a,b,Raised,5);
 Rect(ImVec2(p.x+w*f0,a.y),ImVec2(p.x+w*f1,b.y),Accent,5);
 auto knob=[&](float t){ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x+w*t,(a.y+b.y)/2),S(8),AccentBright,24);};
 knob(f0);knob(f1);
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowSlider)));
 return changed;
}

bool ChoiceRow(const char* id,const char* label,Client::Choice& choice){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 if(choice.items.empty())return false;
 choice.selected=std::clamp(choice.selected,0,int(choice.items.size())-1);
 const char* current=choice.items[choice.selected].c_str();
 RowLabel(ImVec2(p.x,p.y+S(6)),label,Muted,20,ImMax(1.f,w*.45f-S(8)));
 float cw=std::min(w*.54f,std::max(S(64),TextSize(current,18).x+S(36)));
 ImVec2 b(p.x+w-cw,p.y+S(1));
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(b);
 ImGui::InvisibleButton("##combo",ImVec2(cw,S(32)));
 Remember(id,b,ImVec2(b.x+cw,b.y+S(32)));
 bool hovered=ImGui::IsItemHovered(),open=ImGui::IsPopupOpen("options");
 Rect(b,ImVec2(b.x+cw,b.y+S(32)),hovered||open?FieldHover:Field,8);
 ImGui::GetWindowDrawList()->AddRect(b,ImVec2(b.x+cw,b.y+S(32)),open?Fade(Accent,.75f):hovered?Mix(Line,Muted,.4f):Line,S(8),0,S(1));
 float curH=TextSize(current,18).y;
 LabelClipped(ImVec2(b.x+S(10),b.y+(S(32)-curH)*.5f),current,Text,18,cw-S(30));
 ImDrawList* draw=ImGui::GetWindowDrawList();
 ImVec2 a(b.x+cw-S(18),b.y+S(14));
 draw->AddLine(a,ImVec2(a.x+S(4),a.y+S(4)),Muted,S(1.4f));
 draw->AddLine(ImVec2(a.x+S(4),a.y+S(4)),ImVec2(a.x+S(8),a.y),Muted,S(1.4f));
 if(ImGui::IsItemClicked())ImGui::OpenPopup("options");
 float maxItemW=cw;
 for(const auto& item:choice.items)maxItemW=std::max(maxItemW,TextSize(item.c_str(),18).x+S(44));
 float popupWidth=std::min(w*.7f,maxItemW);
 ImGui::SetNextWindowPos(ImVec2(b.x+cw-popupWidth,b.y+S(36)));
 ImGui::SetNextWindowSize(ImVec2(popupWidth,0));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(5),S(5)));
 ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,S(10));
 ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize,1);
 ImGui::PushStyleColor(ImGuiCol_PopupBg,ImVec4(21/255.f,21/255.f,21/255.f,.98f));
 ImGui::PushStyleColor(ImGuiCol_Border,ImGui::ColorConvertU32ToFloat4(Line));
 ImGui::PushFont(FontFor(18),S(18));
 if(ImGui::BeginPopup("options")){
  for(int i=0;i<int(choice.items.size());++i){
   ImGui::PushID(i);
   ImVec2 at=ImGui::GetCursorScreenPos();float iw=ImGui::GetContentRegionAvail().x;
   bool clicked=ImGui::InvisibleButton("##item",ImVec2(iw,S(30)));
   bool itemHovered=ImGui::IsItemHovered();
   bool sel=choice.selected==i;
   if(sel)Rect(at,ImVec2(at.x+iw,at.y+S(30)),Fade(Accent,.16f),7);
   else if(itemHovered)Rect(at,ImVec2(at.x+iw,at.y+S(30)),FieldHover,7);
   float ih=TextSize(choice.items[i].c_str(),18).y;
   LabelClipped(ImVec2(at.x+S(10),at.y+(S(30)-ih)*.5f),choice.items[i].c_str(),sel?White:Text,18,iw-S(32));
   if(sel){
    ImVec2 check(at.x+iw-S(14),at.y+S(15));
    ImDrawList* popupDraw=ImGui::GetWindowDrawList();
    popupDraw->AddLine(ImVec2(check.x-S(4),check.y),ImVec2(check.x-S(1),check.y+S(3)),Accent,S(1.7f));
    popupDraw->AddLine(ImVec2(check.x-S(1),check.y+S(3)),ImVec2(check.x+S(5),check.y-S(4)),Accent,S(1.7f));
   }
   Remember((std::string(id)+".option."+std::to_string(i)).c_str(),at,ImVec2(at.x+iw,at.y+S(30)));
   if(clicked){choice.selected=i;changed=true;ImGui::CloseCurrentPopup();}
   ImGui::PopID();
  }
  ImGui::EndPopup();
 }
 ImGui::PopFont();
 ImGui::PopStyleColor(2);
 ImGui::PopStyleVar(3);
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowChoice)));
 return changed;
}

bool MultiRow(const char* id,const char* label,Client::MultiBoolean& values){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 int enabled=0;for(const auto& item:values.items)enabled+=item.enabled?1:0;
 std::string summary=std::to_string(enabled)+" / "+std::to_string(values.items.size());
 RowLabel(ImVec2(p.x,p.y+S(6)),label,Muted,20,ImMax(1.f,w*.45f-S(8)));
 float cw=std::min(w*.54f,std::max(S(68),TextSize(summary.c_str(),18).x+S(36)));
 ImVec2 b(p.x+w-cw,p.y+S(1));
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(b);
 ImGui::InvisibleButton("##multi",ImVec2(cw,S(32)));
 Remember(id,b,ImVec2(b.x+cw,b.y+S(32)));
 bool hovered=ImGui::IsItemHovered(),open=ImGui::IsPopupOpen("items");
 Rect(b,ImVec2(b.x+cw,b.y+S(32)),hovered||open?FieldHover:Field,8);
 ImGui::GetWindowDrawList()->AddRect(b,ImVec2(b.x+cw,b.y+S(32)),open?Fade(Accent,.75f):hovered?Mix(Line,Muted,.4f):Line,S(8),0,S(1));
 float sumH=TextSize(summary.c_str(),18).y;
 LabelClipped(ImVec2(b.x+S(10),b.y+(S(32)-sumH)*.5f),summary.c_str(),Text,18,cw-S(30));
 ImDrawList* draw=ImGui::GetWindowDrawList();
 ImVec2 a(b.x+cw-S(18),b.y+S(14));
 draw->AddLine(a,ImVec2(a.x+S(4),a.y+S(4)),Muted,S(1.4f));
 draw->AddLine(ImVec2(a.x+S(4),a.y+S(4)),ImVec2(a.x+S(8),a.y),Muted,S(1.4f));
 if(ImGui::IsItemClicked())ImGui::OpenPopup("items");
 ImGui::SetNextWindowPos(ImVec2(b.x+cw-std::max(cw,S(210)),b.y+S(36)));
 ImGui::SetNextWindowSize(ImVec2(std::max(cw,S(210)),0));
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(6),S(6)));
 ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,S(12));
 ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize,1);
 ImGui::PushStyleColor(ImGuiCol_PopupBg,ImVec4(21/255.f,21/255.f,21/255.f,.98f));
 ImGui::PushStyleColor(ImGuiCol_Border,ImGui::ColorConvertU32ToFloat4(Line));
 ImGui::PushFont(FontFor(18),S(18));
 if(ImGui::BeginPopup("items")){
  float width=ImGui::GetContentRegionAvail().x;
  for(auto& item:values.items){
   ImGui::PushID(item.id.c_str());
   ImVec2 at=ImGui::GetCursorScreenPos();
   if(ImGui::InvisibleButton("##item",ImVec2(width,S(32)))){item.enabled=!item.enabled;changed=true;}
   bool itemHovered=ImGui::IsItemHovered();
   if(itemHovered)Rect(at,ImVec2(at.x+width,at.y+S(32)),Raised,6);
   ImVec2 box(at.x+S(8),at.y+S(7));
   Rect(box,ImVec2(box.x+S(18),box.y+S(18)),item.enabled?Accent:Raised,4);
   if(!item.enabled)ImGui::GetWindowDrawList()->AddRect(box,ImVec2(box.x+S(18),box.y+S(18)),Line,S(4),0,S(1));
   if(item.enabled){
    ImDrawList* popupDraw=ImGui::GetWindowDrawList();
    popupDraw->AddLine(ImVec2(box.x+S(4),box.y+S(9)),ImVec2(box.x+S(8),box.y+S(13)),AccentInk,S(1.6f));
    popupDraw->AddLine(ImVec2(box.x+S(8),box.y+S(13)),ImVec2(box.x+S(14),box.y+S(5)),AccentInk,S(1.6f));
   }
   LabelClipped(ImVec2(at.x+S(34),at.y+S(6)),item.label.c_str(),item.enabled?Text:Muted,18,width-S(40));
   Remember((std::string(id)+".item."+item.id).c_str(),at,ImVec2(at.x+width,at.y+S(32)));
   ImGui::PopID();
  }
  ImGui::EndPopup();
 }
 ImGui::PopFont();
 ImGui::PopStyleColor(2);
 ImGui::PopStyleVar(3);
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowMulti)));
 return changed;
}

bool BindRow(const char* id,const char* label,int& key,int*& capture){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 bool active=capture==&key;
 LabelClipped(ImVec2(p.x,p.y+S(7)),label,active?White:Muted,20,ImMax(1.f,w*.4f-S(8)));
 float cw=std::min(w*.54f,S(150));
 ImVec2 b(p.x+w-cw,p.y);
 const char* rawKey=nullptr;
 if(key==1001)rawKey="Wheel Up";
 else if(key==1002)rawKey="Wheel Down";
 else if(key)rawKey=ImGui::GetKeyName((ImGuiKey)key);
 std::string caption=active?"Нажмите клавишу":(rawKey&&*rawKey?rawKey:"Не задано");
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(b);
 bool clicked=ImGui::InvisibleButton("##bind",ImVec2(cw,S(32)));
 Remember(id,b,ImVec2(b.x+cw,b.y+S(32)));
 bool hovered=ImGui::IsItemHovered();
 Rect(b,ImVec2(b.x+cw,b.y+S(32)),active?Fade(Accent,.22f):hovered?FieldHover:Field,8);
 ImGui::GetWindowDrawList()->AddRect(b,ImVec2(b.x+cw,b.y+S(32)),active?Fade(Accent,.95f):hovered?Mix(Line,Muted,.45f):Line,S(8),0,S(1));
 float textWidth=TextSize(caption.c_str(),18).x;
 LabelClipped(ImVec2(b.x+(cw-textWidth)/2,b.y+S(7)),caption.c_str(),active?White:(key?Text:Muted),18,cw-S(12));
 if(clicked)capture=active?nullptr:&key;
 if(hovered){
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,S(8));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(10),S(6)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,1.f);
  ImGui::PushStyleColor(ImGuiCol_PopupBg,ImVec4(20/255.f,20/255.f,24/255.f,.96f));
  ImGui::PushStyleColor(ImGuiCol_Border,ImGui::ColorConvertU32ToFloat4(Line));
  ImGui::PushFont(FontFor(14),S(14));
  ImGui::BeginTooltip();
  ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Text),"%s",active?"Esc — отмена":"ЛКМ — назначить  ·  ПКМ — очистить");
  ImGui::EndTooltip();
  ImGui::PopFont();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
  if(ImGui::IsMouseClicked(ImGuiMouseButton_Right)&&key!=0){key=0;if(active)capture=nullptr;changed=true;}
 }
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowBind)));
 return changed;
}

bool TextRow(const char* id,const char* label,std::string& value){
 ImVec2 p=ImGui::GetCursorScreenPos();float w=ImGui::GetContentRegionAvail().x;bool changed=false;
 Label(ImVec2(p.x,p.y+S(2)),label,Muted,19);
 char buffer[129]{};size_t length=std::min<size_t>(value.size(),128);std::memcpy(buffer,value.data(),length);buffer[length]=0;
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(25)));
 ImGui::SetNextItemWidth(w);
 ImGui::PushFont(FontFor(18),S(18));
 ImGui::PushStyleColor(ImGuiCol_FrameBg,ImVec4(22/255.f,22/255.f,22/255.f,1));
 ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,ImVec4(26/255.f,26/255.f,26/255.f,1));
 ImGui::PushStyleColor(ImGuiCol_FrameBgActive,ImVec4(24/255.f,24/255.f,24/255.f,1));
 ImGui::PushStyleColor(ImGuiCol_Text,ImGui::ColorConvertU32ToFloat4(White));
 ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,S(8));
 ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(S(12),S(9)));
 bool edited=ImGui::InputText("##input",buffer,sizeof(buffer));
 ImVec2 inMin=ImGui::GetItemRectMin(),inMax=ImGui::GetItemRectMax();
 bool hovered=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
 ImGui::GetWindowDrawList()->AddRect(inMin,inMax,active?Fade(Accent,.9f):hovered?Mix(Line,Muted,.45f):Line,S(8),0,S(1));
 ImGui::PopStyleVar(2);ImGui::PopStyleColor(4);ImGui::PopFont();
 Remember(id,inMin,inMax);
 if(edited&&value!=buffer){value=buffer;changed=true;}
 ImGui::PopID();
 ImGui::SetCursorScreenPos(ImVec2(p.x,p.y+S(RowText)));
 return changed;
}

float SettingRowHeight(const Client::Setting& setting){
 return std::visit([](const auto& value)->float{
  using T=std::decay_t<decltype(value)>;
  if constexpr(std::is_same_v<T,bool>)return RowToggle;
  else if constexpr(std::is_same_v<T,float>||std::is_same_v<T,int>||std::is_same_v<T,Client::Range>)return RowSlider;
  else if constexpr(std::is_same_v<T,Client::Choice>)return RowChoice;
  else if constexpr(std::is_same_v<T,Client::MultiBoolean>)return RowMulti;
  else if constexpr(std::is_same_v<T,std::array<float,4>>)return RowColor;
  else return RowText;
 },setting.value);
}

bool SettingRow(Client::Setting& setting,int*& capture,const char* labelOverride){
 return std::visit([&](auto& value)->bool{
  using T=std::decay_t<decltype(value)>;
  const char* label=labelOverride&&*labelOverride?labelOverride:setting.label.c_str();
  const char* id=setting.id.c_str();
  if constexpr(std::is_same_v<T,bool>)return ToggleRow(id,label,value);
  else if constexpr(std::is_same_v<T,float>)return SliderRow(id,label,value,setting.minimum,setting.maximum,setting.step,NumberFormat(setting.minimum,setting.maximum,setting.step));
  else if constexpr(std::is_same_v<T,int>){
   if(setting.id=="activateKey")return BindRow(id,label,value,capture);
   float temp=float(value);
   bool changed=SliderRow(id,label,temp,setting.minimum,setting.maximum,std::max(setting.step,1.f),NumberFormat(setting.minimum,setting.maximum,std::max(setting.step,1.f)));
   if(changed)value=int(std::lround(temp));
   return changed;
  }
  else if constexpr(std::is_same_v<T,Client::Range>)return RangeRow(id,label,value,setting.minimum,setting.maximum,setting.step);
  else if constexpr(std::is_same_v<T,Client::Choice>)return ChoiceRow(id,label,value);
  else if constexpr(std::is_same_v<T,Client::MultiBoolean>)return MultiRow(id,label,value);
  else if constexpr(std::is_same_v<T,std::array<float,4>>)return ColorRow(id,label,value);
  else return TextRow(id,label,value);
 },setting.value);
}

bool AccentButton(const char* id,const char* label,ImVec2 p,ImVec2 size){
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton("##button",size);
 Remember(id,p,ImVec2(p.x+size.x,p.y+size.y));
 bool hovered=ImGui::IsItemHovered(),held=ImGui::IsItemActive();
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),held?Mix(Accent,Base,.15f):hovered?Mix(Accent,White,.15f):Accent,10);
 ImVec2 text=TextSize(label,20);
 Label(ImVec2(p.x+(size.x-text.x)/2,p.y+(size.y-text.y)/2),label,AccentInk,20);
 ImGui::PopID();return clicked;
}

bool DarkButton(const char* id,const char* label,ImVec2 p,ImVec2 size){
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton("##button",size);
 Remember(id,p,ImVec2(p.x+size.x,p.y+size.y));
 bool hovered=ImGui::IsItemHovered(),held=ImGui::IsItemActive();
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),held?Raised:hovered?Mix(Raised,White,.1f):Raised,10);
 ImGui::GetWindowDrawList()->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),Line,S(10),0,S(1));
 ImVec2 text=TextSize(label,20);
 Label(ImVec2(p.x+(size.x-text.x)/2,p.y+(size.y-text.y)/2),label,Text,20);
 ImGui::PopID();return clicked;
}

bool IconAccentButton(const char* id,int icon,const char* tooltip,ImVec2 p,ImVec2 size){
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton("##icon_btn",size);
 Remember(id,p,ImVec2(p.x+size.x,p.y+size.y));
 bool hovered=ImGui::IsItemHovered(),held=ImGui::IsItemActive();
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),held?Mix(Accent,Base,.15f):hovered?Mix(Accent,White,.15f):Accent,8);
 DrawIcon(ImGui::GetWindowDrawList(),ImVec2(p.x+size.x*.5f,p.y+size.y*.5f),icon,AccentInk,std::min(size.x,size.y)*.52f);
 if(hovered&&tooltip&&*tooltip)ImGui::SetTooltip("%s",tooltip);
 ImGui::PopID();return clicked;
}

bool IconDarkButton(const char* id,int icon,const char* tooltip,ImVec2 p,ImVec2 size){
 ImGui::PushID(id);
 ImGui::SetCursorScreenPos(p);
 bool clicked=ImGui::InvisibleButton("##icon_btn",size);
 Remember(id,p,ImVec2(p.x+size.x,p.y+size.y));
 bool hovered=ImGui::IsItemHovered(),held=ImGui::IsItemActive();
 Rect(p,ImVec2(p.x+size.x,p.y+size.y),held?Raised:hovered?Mix(Raised,White,.12f):Raised,8);
 ImGui::GetWindowDrawList()->AddRect(p,ImVec2(p.x+size.x,p.y+size.y),hovered?Mix(Line,Muted,.45f):Line,S(8),0,S(1));
 DrawIcon(ImGui::GetWindowDrawList(),ImVec2(p.x+size.x*.5f,p.y+size.y*.5f),icon,hovered?White:Text,std::min(size.x,size.y)*.52f);
 if(hovered&&tooltip&&*tooltip)ImGui::SetTooltip("%s",tooltip);
 ImGui::PopID();return clicked;
}
}
