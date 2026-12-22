#pragma once
#include "jvm_bridge.h"
#include "MinHook.h"
#include "callback_lifetime.h"
#include "manual_map.h"
namespace Combat {
using InvokePV=void(JNICALL*)(JNIEnv*,jclass,jlong,jlong);
inline InvokePV originalInvokePV=nullptr;
inline void JNICALL ObserveInvokePV(JNIEnv* env,jclass type,jlong argument,jlong address){
 CallbackLifetime::Lease callback;

 if(ManualMap::EnsureThreadTls())ObserveJavaEnvironment(env);
 originalInvokePV(env,type,argument,address);
}
inline bool InstallJniObserver(){
 HMODULE lwjgl=GetModuleHandleW(L"lwjgl.dll");
 auto invoke=lwjgl?(void*)GetProcAddress(lwjgl,"Java_org_lwjgl_system_JNI_invokePV__JJ"):nullptr;
 if(!invoke)return false;
 if(MH_CreateHook(invoke,(void*)ObserveInvokePV,(void**)&originalInvokePV)!=MH_OK)return false;
 return MH_EnableHook(invoke)==MH_OK;
}
}
