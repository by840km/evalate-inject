#pragma once
#include "imgui.h"
#include "client.h"
#include "menu_icons.h"
#include <array>
#include <string>

namespace MenuUi {

extern ImU32 Base,Panel,Raised,Line,Field,FieldHover;
constexpr ImU32 Muted=IM_COL32(139,139,150,255),Text=IM_COL32(205,205,214,255),White=IM_COL32(245,245,247,255);

extern ImU32 Accent,AccentBright,AccentEdge,AccentInk;

constexpr float RowGap=10.f;
constexpr float RowToggle=34.f,RowSlider=54.f,RowChoice=44.f,RowColor=40.f,RowText=74.f,RowBind=44.f,RowMulti=44.f;

extern float Scale;
inline float S(float value){return value*Scale;}
void SetAccent(const std::array<float,4>& color);
void SetThemeColors(const std::array<float,4>& panel,const std::array<float,4>& border,float cardAlpha);

void SetFonts(ImFont* regular,ImFont* medium,ImFont* semibold);
void SetMcTextures(ImTextureData* steve,ImTextureData* armor);
bool HasMcTextures();
ImTextureRef SteveTexture();
ImTextureRef ArmorAtlasTexture();
ImFont* FontFor(float nominalSize);
ImVec2 TextSize(const char* text,float size);
ImU32 Mix(ImU32 a,ImU32 b,float t);
ImU32 Fade(ImU32 color,float opacity);
void Label(ImVec2 p,const char* text,ImU32 color=Text,float size=20.f);
void LabelClipped(ImVec2 p,const char* text,ImU32 color,float size,float maxWidth);
void Rect(ImVec2 a,ImVec2 b,ImU32 color,float radius=8.f);
void FadeWindow(ImDrawList* draw,float opacity);

void SetRecording(bool enabled);
void BeginFrame(bool record);
void SetScope(const char* scope);
void Remember(const char* key,ImVec2 a,ImVec2 b);
bool Lookup(const char* key,float* x,float* y,float* w,float* h);

bool Chip(const char* id,const char* caption,ImVec2 p,ImVec2 size,bool selected,int icon=-1,bool accent=true,float reveal=1.f);
bool ToggleAt(const char* id,bool& value,ImVec2 p,const char* hitKey=nullptr);
bool ToggleRow(const char* id,const char* label,bool& value);
bool ColorRow(const char* id,const char* label,std::array<float,4>& color);
bool SliderRow(const char* id,const char* label,float& value,float minimum,float maximum,float step,const char* format);
bool RangeRow(const char* id,const char* label,Client::Range& range,float minimum,float maximum,float step);
bool ChoiceRow(const char* id,const char* label,Client::Choice& choice);
bool MultiRow(const char* id,const char* label,Client::MultiBoolean& values);
bool BindRow(const char* id,const char* label,int& key,int*& capture);
bool TextRow(const char* id,const char* label,std::string& value);
bool SettingRow(Client::Setting& setting,int*& capture,const char* labelOverride=nullptr);
float SettingRowHeight(const Client::Setting& setting);
bool AccentButton(const char* id,const char* label,ImVec2 p,ImVec2 size);
bool DarkButton(const char* id,const char* label,ImVec2 p,ImVec2 size);
bool IconAccentButton(const char* id,int icon,const char* tooltip,ImVec2 p,ImVec2 size);
bool IconDarkButton(const char* id,int icon,const char* tooltip,ImVec2 p,ImVec2 size);
const char* NumberFormat(float minimum,float maximum,float step);
}
