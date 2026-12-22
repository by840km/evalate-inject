#pragma once
#include "imgui.h"
namespace MenuUi {
enum IconIndex {
 IconAperture=0,IconPerson=1,IconGrid=2,IconFileClock=3,IconSettings=4,IconSiren=5,IconSearch=6,
 IconSave=7,IconDownload=8,IconTrash=9,IconPlus=10,IconCheck=11,IconClose=12,
 IconGlobe=13,IconHand=14,IconEye=15,
 IconHelmet=16,IconChestplate=17,IconLeggings=18,IconBoots=19,IconFriend=20,IconSparkle=21,
 IconCount=22
};

bool LoadIcons();
void FreeIcons();
void DrawIcon(ImDrawList* draw,ImVec2 center,int icon,ImU32 color,float size);
}
