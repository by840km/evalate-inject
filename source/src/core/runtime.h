#pragma once
#include <functional>
#include <vector>

class Runtime {
 struct Module { std::function<bool()> start; std::function<void()> frame,stop; };
 std::vector<Module> modules;
 size_t started=0;
 bool running=false;
public:
 void Add(std::function<bool()> start,std::function<void()> frame,std::function<void()> stop){
  modules.push_back({start,frame,stop});
 }
 bool Start(){
  if(running)return true;
  for(auto& module:modules){
   if(!module.start()){Stop();return false;}
   ++started;
  }
  return running=true;
 }
 void Frame(){if(running)for(size_t i=0;i<started;++i)modules[i].frame();}
 void Stop(){running=false;while(started)modules[--started].stop();}
 bool Running()const{return running;}
};
