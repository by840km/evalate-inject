#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include "client.h"
#include "combat_settings.h"
#include "json.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>
using json=nlohmann::json;
namespace Client {
namespace {
Setting& Find(std::vector<Setting>& list,const std::string& id){
 auto found=std::find_if(list.begin(),list.end(),[&](auto& s){return s.id==id;});
 if(found==list.end())throw std::out_of_range("Unknown setting: "+id);return *found;
}
std::string Trim(const std::string& text){
 size_t first=0,last=text.size();
 while(first<last&&(unsigned char)text[first]<=' ')++first;
 while(last>first&&(unsigned char)text[last-1]<=' ')--last;
 return text.substr(first,last-first);
}
char LowerAscii(char c){return (c>='A'&&c<='Z')?(char)(c+32):c;}
bool SameName(const std::string& a,const std::string& b){
 if(a.size()!=b.size())return false;
 for(size_t i=0;i<a.size();++i)if(LowerAscii(a[i])!=LowerAscii(b[i]))return false;
 return true;
}
json EncodeFriends(const std::vector<std::string>& friends){return json(friends);}
std::vector<std::string> DecodeFriends(const json& root){
 std::vector<std::string> result;
 if(!root.contains("friends"))return result;
 const auto& list=root.at("friends");
 if(!list.is_array()||list.size()>256)throw std::runtime_error("Invalid friend list");
 for(const auto& item:list){
  if(!item.is_string())throw std::runtime_error("Invalid friend entry");
  std::string name=Trim(item.get<std::string>());
  if(!Client::App::ValidFriend(name))throw std::runtime_error("Invalid friend name");
  if(std::none_of(result.begin(),result.end(),[&](const auto& other){return SameName(other,name);}))result.push_back(std::move(name));
 }
 return result;
}
json Encode(const std::vector<Setting>& settings){
 json result=json::object();for(const auto& s:settings)std::visit([&](const auto& value){
  using T=std::decay_t<decltype(value)>;
  if constexpr(std::is_same_v<T,MultiBoolean>){result[s.id]=json::object();for(const auto& item:value.items)result[s.id][item.id]=item.enabled;}
  else if constexpr(std::is_same_v<T,Choice>){result[s.id]=value.items.at(value.selected);}
  else if constexpr(std::is_same_v<T,Range>){result[s.id]={value.minimum,value.maximum};}
  else result[s.id]=value;
 },s.value);return result;
}
void Decode(std::vector<Setting>& settings,const json& data){
 if(!data.is_object())return;
 for(auto& s:settings){
  if(!data.contains(s.id))continue;const auto& item=data.at(s.id);
  s.value=std::visit([&](const auto& previous)->Value{
   using T=std::decay_t<decltype(previous)>;
   if constexpr(std::is_same_v<T,bool>){if(!item.is_boolean())return previous;return item.get<bool>();}
   else if constexpr(std::is_same_v<T,int>){if(!item.is_number_integer())return previous;auto v=item.get<long long>();return (int)std::clamp(v,(long long)s.minimum,(long long)s.maximum);}
   else if constexpr(std::is_same_v<T,float>){if(!item.is_number())return previous;float v=item.get<float>();if(!std::isfinite(v))return previous;v=std::clamp(v,s.minimum,s.maximum);if(s.step>0)v=std::round(v/s.step)*s.step;return std::clamp(v,s.minimum,s.maximum);}
   else if constexpr(std::is_same_v<T,std::string>){if(!item.is_string())return previous;auto v=item.get<std::string>();if(v.size()>512)return previous;return v;}
   else if constexpr(std::is_same_v<T,MultiBoolean>){
    if(!item.is_object())return previous;
    auto next=previous;for(auto& flag:next.items)if(item.contains(flag.id)&&item[flag.id].is_boolean())flag.enabled=item[flag.id].get<bool>();return next;
   }else if constexpr(std::is_same_v<T,Choice>){
    if(!item.is_string())return previous;auto next=previous;auto found=std::find(next.items.begin(),next.items.end(),item.get<std::string>());if(found!=next.items.end())next.selected=(int)(found-next.items.begin());return next;
   }else if constexpr(std::is_same_v<T,Range>){
    if(!item.is_array()||item.size()!=2||!item[0].is_number()||!item[1].is_number())return previous;
    float a=item[0].get<float>(),b=item[1].get<float>();if(!std::isfinite(a)||!std::isfinite(b))return previous;a=std::clamp(a,s.minimum,s.maximum);b=std::clamp(b,s.minimum,s.maximum);if(s.step>0){a=std::round(a/s.step)*s.step;b=std::round(b/s.step)*s.step;}a=std::clamp(a,s.minimum,s.maximum);b=std::clamp(b,s.minimum,s.maximum);return Range{std::min(a,b),std::max(a,b)};
   }else {if(!item.is_array()||item.size()!=4)return previous;std::array<float,4> color{};for(int i=0;i<4;++i){if(!item[i].is_number())return previous;float v=item[i].get<float>();if(!std::isfinite(v))return previous;color[i]=std::clamp(v,0.f,1.f);}return color;}
  },s.value);
 }
}
void AtomicWrite(const std::filesystem::path& target,const std::string& bytes){
 std::filesystem::create_directories(target.parent_path());
 auto temporary=target;temporary+=L".tmp-"+std::to_wstring(GetCurrentProcessId());
 try {
  {std::ofstream out(temporary,std::ios::binary|std::ios::trunc);out.exceptions(std::ios::failbit|std::ios::badbit);out.write(bytes.data(),bytes.size());out.flush();}
  if(!MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Atomic file replacement failed");
 }catch(...){std::error_code ec;std::filesystem::remove(temporary,ec);throw;}
}

struct WriteQueue {
 std::mutex lock;std::condition_variable wake,done;
 std::deque<std::pair<std::filesystem::path,std::string>> pending;
 std::thread worker;bool busy=false,quit=false;
 ~WriteQueue(){Stop();}
 void Push(std::filesystem::path target,std::string bytes){
  {std::lock_guard<std::mutex> guard(lock);if(!worker.joinable()){quit=false;worker=std::thread([this]{Run();});}pending.emplace_back(std::move(target),std::move(bytes));}
  wake.notify_one();
 }
 void Flush(){std::unique_lock<std::mutex> guard(lock);done.wait(guard,[this]{return pending.empty()&&!busy;});}

 void Stop(){
  std::thread joining;
  {std::lock_guard<std::mutex> guard(lock);quit=true;joining=std::move(worker);}
  wake.notify_all();
  if(joining.joinable())joining.join();
 }
 void Run(){
  std::unique_lock<std::mutex> guard(lock);
  for(;;){
   wake.wait(guard,[this]{return quit||!pending.empty();});
   if(pending.empty()){if(quit)return;continue;}
   auto job=std::move(pending.front());pending.pop_front();busy=true;guard.unlock();
   try{AtomicWrite(job.first,job.second);}catch(...){}
   guard.lock();busy=false;done.notify_all();
  }
 }
};
WriteQueue& Writes(){static WriteQueue queue;return queue;}
}
void AsyncWrite(std::filesystem::path target,std::string bytes){Writes().Push(std::move(target),std::move(bytes));}
void FlushWrites(){Writes().Flush();}
void ShutdownWrites(){Writes().Stop();}
Setting& Module::Get(const std::string& id){return Find(settings,id);}
Setting& App::Option(const std::string& id){return Find(options,id);}
Module& App::Get(const std::string& id){for(auto& m:modules)if(m.id==id)return m;throw std::out_of_range("Unknown module");}
Category& App::AddCategory(std::string id,std::string label){for(auto& c:categories)if(c.id==id)throw std::logic_error("Duplicate category");categories.push_back({id,label});return categories.back();}
Module& App::AddModule(std::string category,std::string id,std::string label,std::string description,bool enabled){
 if(std::none_of(categories.begin(),categories.end(),[&](auto& c){return c.id==category;}))throw std::logic_error("Unknown category");
 for(auto& m:modules)if(m.id==id)throw std::logic_error("Duplicate module");
 modules.push_back({id,category,label,description,enabled,false,enabled});return modules.back();
}
Setting& App::AddSetting(std::vector<Setting>& list,std::string id,std::string label,Value value,float minimum,float maximum){
 for(auto& s:list)if(s.id==id)throw std::logic_error("Duplicate setting");list.push_back({id,label,value,value,minimum,maximum});return list.back();
}
App::App(std::filesystem::path configFolder):folder(std::move(configFolder)){
 if(folder.empty()){
  wchar_t custom[32768]{};DWORD length=GetEnvironmentVariableW(L"MCUI_CONFIG_DIR",custom,32768);
  if(length>0&&length<32768)folder=custom;
 }
 if(folder.empty()){
  PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))throw std::runtime_error("LocalAppData unavailable");
  folder=std::filesystem::path(local)/L"MinecraftUI"/L"configs";CoTaskMemFree(local);
 }
 AddCategory("combat","Combat");AddCategory("movement","Movement");AddCategory("visuals","Visuals");AddCategory("misc","Misc");AddCategory("configs","Configs");
 Combat::RegisterSettings(*this);
 auto& wm=AddModule("visuals","watermark","Watermark","Watermark, clock, FPS and frame graph.",true);
 AddSetting(wm.settings,"elements","Elements",MultiBoolean{{{"watermark","Watermark",true},{"clock","Clock",false},{"fps","FPS",true},{"frame_time","Frame time",false},{"graph","Frame graph",false}}});
 AddSetting(wm.settings,"seconds","Show seconds",true);AddSetting(wm.settings,"format24","24-hour format",true);
 AddSetting(wm.settings,"prefix","Clock prefix",std::string(""));AddSetting(wm.settings,"label","Watermark label",std::string("Evalate"));
 AddSetting(wm.settings,"x","Horizontal position (%)",2.f,0,100);AddSetting(wm.settings,"y","Vertical position (%)",2.f,0,100);
 AddSetting(wm.settings,"scale","Text scale",1.f,0.7f,2.5f);AddSetting(wm.settings,"background","Background opacity",0.65f,0,1);
 AddSetting(wm.settings,"color","Text color",std::array<float,4>{0.92f,0.94f,1,1});
 auto& kb=AddModule("visuals","keybinds","Keybinds","Active module keybinds list.",true);
 AddSetting(kb.settings,"keys_x","KeyBind X (%)",25.f,0,100);AddSetting(kb.settings,"keys_y","KeyBind Y (%)",20.f,0,100);
 AddSetting(kb.settings,"scale","Text scale",1.f,0.7f,2.5f);AddSetting(kb.settings,"background","Background opacity",0.65f,0,1);
 AddSetting(kb.settings,"color","Text color",std::array<float,4>{0.92f,0.94f,1,1});
 auto& esp=AddModule("visuals","esp","ESP","Boxes, nametags, health, ping, armor and held items.",false);
 AddSetting(esp.settings,"boxes","Boxes",true);
 AddSetting(esp.settings,"players","Players",true);AddSetting(esp.settings,"mobs","Mobs",false);
 AddSetting(esp.settings,"mode","Mode",Choice{0,{"2D","3D"}});AddSetting(esp.settings,"volume","3D Volume",true);
 AddSetting(esp.settings,"boxColor","Box color",std::array<float,4>{.36f,.55f,1.f,1.f});
 AddSetting(esp.settings,"thickness","Thickness",1.5f,1.f,5.f);esp.settings.back().step=.5f;
 AddSetting(esp.settings,"nametags","Nametags",true);
 AddSetting(esp.settings,"health","Health",true);AddSetting(esp.settings,"ping","Ping",true);
 AddSetting(esp.settings,"armor","Armor above head",true);AddSetting(esp.settings,"hands","Held items below feet",true);
 AddSetting(esp.settings,"background","Tag background",true);
 AddSetting(esp.settings,"maxDistance","Max distance",128.f,16.f,512.f);esp.settings.back().step=1.f;
 AddModule("movement","stream_bypass","StreamBypass","Draws the client in a capture-excluded window so recordings and streams never see it.",false);
 AddModule("movement","gui_move","GuiMove","Allow walking with WASD while the menu is open without moving the camera.",false);
 AddModule("movement","auto_sprint","AutoSprint","Automatically sprints when moving forward.",false);
 {auto& m=AddModule("movement","no_slow","NoSlow","Bypasses item-use slowdown.",false);
 m.status="Waiting for game bridge";
 AddSetting(m.settings,"mode","Mode",Choice{0,{"Grim 1.21","Grim Slot","Vanilla"}});
 AddSetting(m.settings,"food","Food & Potions",true);
 AddSetting(m.settings,"bow","Bow & Crossbow",true);
 AddSetting(m.settings,"shield","Shield",true);
 }
 {auto& m=AddModule("movement","no_delay","NoDelay","Removes jump and item-use delays (20-30ms randomized).",false);
 m.status="Waiting for game bridge";
 AddSetting(m.settings,"jump","No Jump Delay",true);
 AddSetting(m.settings,"use","No Use Delay",true);
 AddSetting(m.settings,"minDelay","Min Delay (ms)",20.f,0.f,50.f);m.settings.back().step=1.f;
 AddSetting(m.settings,"maxDelay","Max Delay (ms)",30.f,0.f,60.f);m.settings.back().step=1.f;
 }
 {auto& m=AddModule("movement","ice_speed","IceSpeed","Places ice under your feet using rotation to accelerate movement.",false);
 m.status="Waiting for game bridge";
 AddSetting(m.settings,"silent","Silent Rotate",true);
 AddSetting(m.settings,"pitch","Place Pitch",84.f,70.f,89.5f);m.settings.back().step=0.5f;
 AddSetting(m.settings,"delay","Place Delay (ms)",75.f,0.f,300.f);m.settings.back().step=5.f;
 AddSetting(m.settings,"autoSwitch","Auto Switch",true);
 AddSetting(m.settings,"switchBack","Switch Back",true);
 AddSetting(m.settings,"onlyMoving","Only Moving",true);
 }
 AddSetting(options,"autosave","Автосохранение пресета",true);AddSetting(options,"scale","Масштаб меню",1.f,0.75f,1.35f);
 AddSetting(options,"accent","Акцентный цвет",std::array<float,4>{96/255.f,134/255.f,168/255.f,1});
 AddSetting(options,"theme","Theme",2,0,6);
 AddSetting(options,"shadows","Disable Shadows",true);
 AddSetting(options,"animation","Длительность анимации",120.f,10,250);
 AddSetting(options,"language","Language",0,0,1);
 AddSetting(options,"profile_nick","Никнейм",std::string(""));
 AddSetting(options,"profile_status","Статус",Choice{0,{"В сети","Не активен","Не беспокоить","Невидимка"}});
 AddSetting(options,"profile_avatar","Аватар",std::string(""));
 AddSetting(options,"profile_banner","Баннер",std::string(""));
 AddSetting(options,"bg_effect","Фон за GUI",Choice{0,{"Выкл","Снег (Зима)","Листва (Осень)","Сакура","Искры"}});
 AddSetting(options,"corner_hat","Шапка / Декор",Choice{0,{"Выкл","Новогодняя","Ушки","Корона","Бойкиссер"}});
 AddSetting(options,"avatar_frame","Рамка аватара",Choice{0,{"Выкл","Неон","Радуга","Огонь","Мороз"}});
 AddSetting(options,"banner_effect","Эффект баннера",Choice{0,{"Выкл","Снег","Искры","Волны"}});
 AddSetting(options,"gui_style","Стиль GUI",Choice{0,{"Непрозрачное","Прозрачное 90%","Blur","Liquid Glass"}});
 AddSetting(options,"gui_opacity","Прозрачность",1.f,0.35f,1.f);
 AddSetting(options,"panel_color","Цвет фона",std::array<float,4>{20/255.f,20/255.f,20/255.f,1.f});
 AddSetting(options,"border_color","Цвет обводки",std::array<float,4>{38/255.f,38/255.f,38/255.f,1.f});
 AddSetting(options,"border_thickness","Толщина обводки",1.f,0.5f,3.f);
 Option("animation").step=1.f;Option("scale").step=.05f;
 Option("gui_opacity").step=.05f;Option("border_thickness").step=.25f;
}
void App::Sync(Module& module){bool want=active&&module.enabled;if(want==module.running)return;if(want){if(module.onStart)module.onStart();module.running=true;}else {module.running=false;if(module.onStop)module.onStop();}}
void App::SetRuntime(bool enabled){active=enabled;if(active){for(auto& m:modules)Sync(m);}else{for(auto i=modules.rbegin();i!=modules.rend();++i)Sync(*i);}}
void App::SetEnabled(Module& module,bool enabled){if(module.enabled!=enabled){module.enabled=enabled;Sync(module);Changed();}}
void App::Changed(){dirty=true;edited=std::chrono::steady_clock::now();}
void App::Tick(){
 if(!dirty||!std::get<bool>(Option("autosave").value)||std::chrono::steady_clock::now()-edited<=std::chrono::seconds(1))return;
 try {
  if(!ValidName(profile))throw std::runtime_error("Use 1-40 letters, digits, _ or -");
  json root={{"schema",2},{"client",Encode(options)},{"friends",EncodeFriends(friends)},{"modules",json::object()}};
  for(const auto& m:modules)root["modules"][m.id]={{"enabled",m.enabled},{"bind",m.bind},{"settings",Encode(m.settings)}};

  AsyncWrite(folder/(profile+".json"),root.dump(2));
  AsyncWrite(folder/L"active.txt",profile);
  dirty=false;status="Saved "+profile;
 }catch(const std::exception& e){status=e.what();edited=std::chrono::steady_clock::now();}
}
void App::Reset(Module& module){for(auto& s:module.settings)s.value=s.defaults;module.bind=0;Changed();}
bool App::ValidName(const std::string& name){return !name.empty()&&name.size()<=40&&std::all_of(name.begin(),name.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';});}
void App::MarkProfile(const std::string& name){AtomicWrite(folder/L"active.txt",name);}
bool App::Save(const std::string& name){
 try {
  if(!ValidName(name))throw std::runtime_error("Use 1-40 letters, digits, _ or -");
  FlushWrites();
  json root={{"schema",2},{"client",Encode(options)},{"friends",EncodeFriends(friends)},{"modules",json::object()}};
  for(const auto& m:modules)root["modules"][m.id]={{"enabled",m.enabled},{"bind",m.bind},{"settings",Encode(m.settings)}};
  AtomicWrite(folder/(name+".json"),root.dump(2));MarkProfile(name);profile=name;dirty=false;status="Saved "+name;return true;
 }catch(const std::exception& e){status=e.what();return false;}
}
bool App::Load(const std::string& name){
 try {
  if(!ValidName(name))throw std::runtime_error("Invalid profile name");
  FlushWrites();
  auto path=folder/(name+".json");if(std::filesystem::file_size(path)>524288)throw std::runtime_error("Config exceeds 512 KB");
  std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Cannot open profile");json root=json::parse(in);
  if(!root.is_object()||!root.contains("schema")||(root.at("schema")!=1&&root.at("schema")!=2))throw std::runtime_error("Unsupported config schema");
  auto nextOptions=options;auto nextModules=modules;auto nextFriends=DecodeFriends(root);
  for(auto& s:nextOptions)s.value=s.defaults;
  for(auto& m:nextModules){m.enabled=m.defaultEnabled;m.bind=0;for(auto& s:m.settings)s.value=s.defaults;}
  if(root.contains("client"))Decode(nextOptions,root.at("client"));
  if(root.contains("modules")){
   if(!root.at("modules").is_object())throw std::runtime_error("Modules must be an object");
   if(root.at("schema")==1&&!root["modules"].contains("hud")){
    auto& old=root["modules"];
    if(old.contains("clock")||old.contains("watermark")||old.contains("performance")){
     auto object=[&](const char* id){if(!old.contains(id))return json::object();if(!old[id].is_object())throw std::runtime_error("Invalid legacy module");return old[id];};
     auto flag=[](const json& data,const char* key,bool fallback){if(!data.contains(key))return fallback;if(!data[key].is_boolean())throw std::runtime_error("Invalid legacy boolean");return data[key].get<bool>();};
     auto settings=[](const json& data){if(!data.contains("settings"))return json::object();if(!data["settings"].is_object())throw std::runtime_error("Invalid legacy settings");return data["settings"];};
     json clock=object("clock"),mark=object("watermark"),perf=object("performance");
     json cs=settings(clock),ms=settings(mark),ps=settings(perf),merged=json::object();
     bool c=flag(clock,"enabled",false),w=flag(mark,"enabled",true),p=flag(perf,"enabled",false);
     merged["elements"]={{"watermark",w},{"clock",c},{"fps",(w&&flag(ms,"fps",true))||p},{"frame_time",p},{"graph",p&&flag(ps,"graph",true)}};
     for(const char* key:{"seconds","format24","prefix","scale","background","color"})if(cs.contains(key))merged[key]=cs[key];
     if(ms.contains("label"))merged["label"]=ms["label"];
     const auto& position=w?ms:(c?cs:ps);for(const char* key:{"x","y"})if(position.contains(key))merged[key]=position[key];
     const auto& primary=w?mark:(c?clock:perf);
     old["hud"]={{"enabled",c||w||p},{"bind",primary.value("bind",json(0))},{"settings",merged}};
    }
   }
   for(auto& m:nextModules){
    if(!root["modules"].contains(m.id))continue;const auto& item=root["modules"].at(m.id);
    if(!item.is_object())throw std::runtime_error("Invalid module");
    if(item.contains("enabled")){if(!item["enabled"].is_boolean())throw std::runtime_error("Invalid enabled flag");m.enabled=item["enabled"].get<bool>();}
    if(item.contains("bind")){if(!item["bind"].is_number_integer())throw std::runtime_error("Invalid key bind");m.bind=item["bind"].get<int>();if(m.bind<0||m.bind>2048)throw std::runtime_error("Invalid key bind range");}
    if(item.contains("settings"))Decode(m.settings,item.at("settings"));
   }
  }

  MarkProfile(name);options=std::move(nextOptions);friends=std::move(nextFriends);
  for(size_t i=0;i<modules.size();++i){modules[i].settings=std::move(nextModules[i].settings);modules[i].bind=nextModules[i].bind;modules[i].enabled=nextModules[i].enabled;Sync(modules[i]);}
  profile=name;dirty=false;status="Loaded "+name;return true;
 }catch(const std::exception& e){status=e.what();return false;}
}
void App::LoadStartup(){
 std::string selected;{std::ifstream in(folder/L"active.txt");std::getline(in,selected);}
 if(!ValidName(selected))selected="default";
 std::error_code ec;
 if(std::filesystem::exists(folder/(selected+".json"),ec))Load(selected);else if(selected!="default"&&std::filesystem::exists(folder/L"default.json",ec))Load("default");
 if(ec)status="Cannot access config folder: "+ec.message();
}
bool App::Remove(const std::string& name){try{if(!ValidName(name))throw std::runtime_error("Invalid profile name");if(name==profile)throw std::runtime_error("Load another profile before deleting the active one");FlushWrites();if(!std::filesystem::remove(folder/(name+".json")))throw std::runtime_error("Profile not found");status="Deleted "+name;return true;}catch(const std::exception& e){status=e.what();return false;}}
bool App::ValidFriend(const std::string& name){return !name.empty()&&name.size()<=32&&std::all_of(name.begin(),name.end(),[](unsigned char c){return c>=0x20&&c!=0x7f;});}
bool App::AddFriend(const std::string& name){std::string clean=Trim(name);if(!ValidFriend(clean))return false;if(IsFriend(clean))return false;friends.push_back(std::move(clean));Changed();return true;}
bool App::RemoveFriend(const std::string& name){auto found=std::find_if(friends.begin(),friends.end(),[&](const auto& other){return SameName(other,name);});if(found==friends.end())return false;friends.erase(found);Changed();return true;}
bool App::IsFriend(const std::string& name)const{return std::any_of(friends.begin(),friends.end(),[&](const auto& other){return SameName(other,name);});}
std::vector<std::string> App::Profiles()const{std::vector<std::string> result;std::error_code ec;for(std::filesystem::directory_iterator i(folder,ec),end;i!=end&&!ec;i.increment(ec)){if(i->is_regular_file(ec)&&i->path().extension()==L".json"){auto name=i->path().stem().string();if(ValidName(name))result.push_back(name);}}std::sort(result.begin(),result.end());return result;}
App& State(){static App app;return app;}
bool HiddenFromGui(const Module& module){return module.id=="stream_bypass";}
}
