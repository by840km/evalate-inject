#pragma once
#include <windows.h>
#include <string>

class Session {
 struct Control { volatile LONG owner; };
 HANDLE mapping=nullptr, ownerHandle=nullptr;
 Control* control=nullptr;
 DWORD cachedOwner=0;
 DWORD mappedPid=0;
 bool claimed=false;
public:
 Session()=default;
 Session(const Session&)=delete;
 Session& operator=(const Session&)=delete;
 void Close(){
  if(claimed&&control)InterlockedCompareExchange(&control->owner,0,(LONG)GetCurrentProcessId());
  claimed=false;
  if(ownerHandle){CloseHandle(ownerHandle);ownerHandle=nullptr;}
  cachedOwner=0;
  if(control){UnmapViewOfFile(control);control=nullptr;}
  if(mapping){CloseHandle(mapping);mapping=nullptr;}
  mappedPid=0;
 }
 bool Open(DWORD gamePid){
  if(control&&mappedPid==gamePid)return true;
  if(control)Close();
  std::wstring name=L"Local\\MinecraftUI.Session.v3."+std::to_wstring(gamePid);
  mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Control),name.c_str());
  if(mapping){
   control=(Control*)MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Control));
   if(control)mappedPid=gamePid;
   else {CloseHandle(mapping);mapping=nullptr;}
  }
  return control!=nullptr;
 }
 bool Owns()const{
  return claimed&&control&&(DWORD)InterlockedCompareExchange(const_cast<LONG*>(&control->owner),0,0)==GetCurrentProcessId();
 }
 bool Alive(){
  if(!control)return false;
  DWORD pid=(DWORD)InterlockedCompareExchange(&control->owner,0,0);
  if(pid!=cachedOwner){
   if(ownerHandle)CloseHandle(ownerHandle);
   ownerHandle=pid?OpenProcess(SYNCHRONIZE,FALSE,pid):nullptr;cachedOwner=pid;
  }
  return pid && ownerHandle && WaitForSingleObject(ownerHandle,0)==WAIT_TIMEOUT;
 }
 bool Claim(){
  if(!control)return false;
  if(Owns())return true;
  LONG old=InterlockedCompareExchange(&control->owner,0,0);
  if(Alive())return false;
  claimed=InterlockedCompareExchange(&control->owner,(LONG)GetCurrentProcessId(),old)==old;
  return claimed;
 }
 ~Session(){
  Close();
 }
};
