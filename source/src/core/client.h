#pragma once
#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <variant>
#include <vector>
namespace Client {
struct MultiBoolean {
 struct Item { std::string id,label;bool enabled=false; };
 std::vector<Item> items;
 bool Enabled(const std::string& id)const {for(const auto& item:items)if(item.id==id)return item.enabled;return false;}
};
struct Choice { int selected=0;std::vector<std::string> items; };
struct Range { float minimum=0,maximum=0; };
using Value=std::variant<bool,int,float,std::array<float,4>,std::string,MultiBoolean,Choice,Range>;
struct Setting { std::string id,label; Value value,defaults; float minimum=0,maximum=1; float step=0; };
struct Category { std::string id,label; };
struct Module {
 std::string id,category,label,description;
 bool enabled=false,running=false,defaultEnabled=false;int bind=0;
 std::vector<Setting> settings;
 std::function<void()> onStart,onStop,onFrame;
 std::string status;
 bool actionRequested=false;
 Setting& Get(const std::string& id);
};
class App {
 bool active=false,dirty=false;
 std::chrono::steady_clock::time_point edited{};
 std::filesystem::path folder;
 std::string profile="default",status;
 void Sync(Module& module);
 void MarkProfile(const std::string& name);
public:
 std::vector<Category> categories;
 std::vector<Module> modules;
 std::vector<Setting> options;

 std::vector<std::string> friends;
 explicit App(std::filesystem::path configFolder={});
 Category& AddCategory(std::string id,std::string label);
 Module& AddModule(std::string category,std::string id,std::string label,std::string description,bool enabled=false);
 static Setting& AddSetting(std::vector<Setting>& settings,std::string id,std::string label,Value value,float minimum=0,float maximum=1);
 Setting& Option(const std::string& id);
 Module& Get(const std::string& id);
 void SetRuntime(bool enabled);
 void SetEnabled(Module& module,bool enabled);
 void Changed();void Tick();void Reset(Module& module);
 bool Save(const std::string& name);bool Load(const std::string& name);bool Remove(const std::string& name);
 void LoadStartup();
 std::vector<std::string> Profiles()const;
 static bool ValidName(const std::string& name);
 bool AddFriend(const std::string& name);
 bool RemoveFriend(const std::string& name);
 bool IsFriend(const std::string& name)const;
 static bool ValidFriend(const std::string& name);
 const std::filesystem::path& Folder()const{return folder;}
 const std::string& Profile()const{return profile;}
 const std::string& Status()const{return status;}
 bool Dirty()const{return dirty;}
};
App& State();

bool HiddenFromGui(const Module& module);

void AsyncWrite(std::filesystem::path target,std::string bytes);
void FlushWrites();

void ShutdownWrites();
}
