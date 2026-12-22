#include "combat_settings.h"
namespace Combat {
void RegisterSettings(Client::App& app){
 {auto& m=app.AddModule("combat","trigger_bot","TriggerBot","Attacks the target under your crosshair.",false);
 m.status="Waiting for game bridge";
 Client::App::AddSetting(m.settings,"inScreen","Work In Screen",false);
 Client::App::AddSetting(m.settings,"whileUse","While Use",false);
 Client::App::AddSetting(m.settings,"onLeftClick","On Left Click",false);
 Client::App::AddSetting(m.settings,"allItems","All Items",false);
 Client::App::AddSetting(m.settings,"swordDelay","Sword Delay",Client::Range{540.f,550.f},0,1000);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"axeDelay","Axe Delay",Client::Range{780.f,800.f},0,1000);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"maceDelay","Mace Delay",Client::Range{560.f,600.f},0,1000);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"maxReach","Max Reach",3.0f,2.5f,3.2f);
 m.settings.back().step=0.05f;
 Client::App::AddSetting(m.settings,"checkShield","Check Shield",false);
 Client::App::AddSetting(m.settings,"whileAscend","While Ascending",false);
 Client::App::AddSetting(m.settings,"smartCrit","Smart Crit",true);
 Client::App::AddSetting(m.settings,"onlyCritSword","Only Crit Sword",false);
 Client::App::AddSetting(m.settings,"onlyCritAxe","Only Crit Axe",false);
 Client::App::AddSetting(m.settings,"onlyCritMace","Only Crit Mace",true);
 Client::App::AddSetting(m.settings,"swing","Swing Hand",true);
 Client::App::AddSetting(m.settings,"clickSimulation","Click Simulation",false);
 Client::App::AddSetting(m.settings,"strayBypass","Stray Bypass",false);
 Client::App::AddSetting(m.settings,"allEntities","All Entities",false);
 Client::App::AddSetting(m.settings,"useShield","Use Shield",false);
 Client::App::AddSetting(m.settings,"shieldTime","Shield Time",350.f,100,1000);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"respectFriends","Respect friends",true);
 }
 {auto& m=app.AddModule("combat","key_pearl","KeyPearl","Throw one hotbar pearl per activation key press.",false);
 Client::App::AddSetting(m.settings,"activateKey","Activate Key",0,0,2048);
 Client::App::AddSetting(m.settings,"delay","Throw Delay (ticks)",2.f,0,20);m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"switchBack","Switch Back",true);
 Client::App::AddSetting(m.settings,"switchDelay","Return Delay (ticks)",2.f,0,20);m.settings.back().step=1.f;
 }
 {auto& m=app.AddModule("movement","key_winds","KeyWinds","Throw one hotbar wind charge per activation key press.",false);
 Client::App::AddSetting(m.settings,"activateKey","Activate Key",0,0,2048);
 Client::App::AddSetting(m.settings,"silentDown","Silent Down",true);
 Client::App::AddSetting(m.settings,"downPitch","Throw Pitch",89.5f,45.f,90.f);m.settings.back().step=0.5f;
 Client::App::AddSetting(m.settings,"rotSpeed","Rot Speed",120.f,40.f,240.f);m.settings.back().step=5.f;
 Client::App::AddSetting(m.settings,"delay","Throw Delay (ticks)",1.f,0,20);m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"switchBack","Switch Back",true);
 Client::App::AddSetting(m.settings,"switchDelay","Return Delay (ticks)",1.f,0,20);m.settings.back().step=1.f;
 }
 {auto& m=app.AddModule("combat","inventory_totem","InventoryTotem","Moves a totem into the offhand.",false);
 m.status="Waiting for game bridge";
 Client::App::AddSetting(m.settings,"mode","Mode",Client::Choice{0,{"Blatant","Random"}});
 Client::App::AddSetting(m.settings,"delay","Delay",0.f,0,20);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"hotbar","Hotbar",true);
 Client::App::AddSetting(m.settings,"totemSlot","Totem Slot",1.f,1,9);
 m.settings.back().step=1.f;
 Client::App::AddSetting(m.settings,"autoSwitch","Auto Switch",false);
 Client::App::AddSetting(m.settings,"forceTotem","Force Totem",false);
 Client::App::AddSetting(m.settings,"autoOpen","Auto Open",false);
 Client::App::AddSetting(m.settings,"stayOpenFor","Stay Open For",0.f,0,20);
 m.settings.back().step=1.f;
 }
}
}
