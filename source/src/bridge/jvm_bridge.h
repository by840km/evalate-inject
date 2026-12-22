#pragma once
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include "mappings_1_21_11.h"
namespace Combat {
inline std::atomic<JavaVM*> observedVM{nullptr};
inline void ObserveJavaEnvironment(JNIEnv* environment){
 if(!environment||observedVM.load(std::memory_order_acquire))return;
 JavaVM* vm=nullptr;if(environment->GetJavaVM(&vm)==JNI_OK&&vm)observedVM.store(vm,std::memory_order_release);
}
class Jvm {
 JavaVM* vm=nullptr;
 const char* connectError="JVM not found";

 std::unordered_map<std::string_view,jclass> classes;
 std::unordered_map<std::string_view,jmethodID> methods,staticMethods;
 std::unordered_map<std::string_view,jfieldID> fields,staticFields;
 static const Mapping& Map(const char* id){
  static const auto index=[]{
   std::unordered_map<std::string_view,const Mapping*> result;
   result.reserve(sizeof(mappings)/sizeof(*mappings));
   for(const auto& m:mappings)result.emplace(m.id,&m);
   return result;
  }();
  auto found=index.find(id);
  if(found==index.end())throw std::runtime_error(std::string("Unknown mapping: ")+id);
  return *found->second;
 }
public:
 JNIEnv* e=nullptr;
 bool HasReferences()const{return !classes.empty();}
 void ReleaseReferences(){
  for(auto& entry:classes)e->DeleteGlobalRef(entry.second);
  classes.clear();methods.clear();staticMethods.clear();fields.clear();staticFields.clear();
 }
 void Check(){if(e->ExceptionCheck()){e->ExceptionClear();throw std::runtime_error("Java exception during mapped call");}}
 bool TryConnect(){
  if(!vm)vm=observedVM.load(std::memory_order_acquire);
  if(!vm){
   HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
   if(snapshot!=INVALID_HANDLE_VALUE){
    MODULEENTRY32W module{};module.dwSize=sizeof(module);
    if(Module32FirstW(snapshot,&module))do{
     using GetVMs=jint(JNICALL*)(JavaVM**,jsize,jsize*);
     auto get=(GetVMs)GetProcAddress(module.hModule,"JNI_GetCreatedJavaVMs");
     if(get){jsize count=0;JavaVM* found=nullptr;if(get(&found,1,&count)==JNI_OK&&count>0){vm=found;break;}}
    }while(Module32NextW(snapshot,&module));
    CloseHandle(snapshot);
   }
  }
  if(!vm){connectError="JVM does not export JNI_GetCreatedJavaVMs";return false;}
  e=nullptr;

  if(vm->GetEnv((void**)&e,JNI_VERSION_1_8)!=JNI_OK||!e){connectError="Render thread is not attached to JVM";return false;}
  return true;
 }
 void Connect(){if(!TryConnect())throw std::runtime_error(connectError);}
 jclass Class(const char* name){
  auto found=classes.find(name);if(found!=classes.end())return found->second;
  jclass local=e->FindClass(name);if(e->ExceptionCheck()){e->ExceptionClear();local=nullptr;}
  if(!local){
   jclass thread=e->FindClass("java/lang/Thread");Check();
   auto current=e->GetStaticMethodID(thread,"currentThread","()Ljava/lang/Thread;");Check();
   jobject object=e->CallStaticObjectMethod(thread,current);Check();
   auto context=e->GetMethodID(thread,"getContextClassLoader","()Ljava/lang/ClassLoader;");Check();
   jobject loader=e->CallObjectMethod(object,context);Check();
   if(loader){
    jclass type=e->FindClass("java/lang/ClassLoader");auto load=e->GetMethodID(type,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;");Check();
    std::string dotted=name;std::replace(dotted.begin(),dotted.end(),'/','.');jstring text=e->NewStringUTF(dotted.c_str());
    local=(jclass)e->CallObjectMethod(loader,load,text);if(e->ExceptionCheck()){e->ExceptionClear();local=nullptr;}
   }
  }
  if(!local)throw std::runtime_error(std::string("Cannot load ")+name+" (Fabric 1.21.11 required)");
  jclass global=(jclass)e->NewGlobalRef(local);Check();e->DeleteLocalRef(local);classes.emplace(name,global);return global;
 }
 jmethodID Method(const char* id,bool isStatic=false){
  auto& cache=isStatic?staticMethods:methods;
  auto found=cache.find(id);if(found!=cache.end())return found->second;
  const auto& map=Map(id);jclass type=Class(map.owner);auto method=isStatic?e->GetStaticMethodID(type,id,map.signature):e->GetMethodID(type,id,map.signature);
  if(e->ExceptionCheck()||!method){e->ExceptionClear();throw std::runtime_error(std::string("Method mismatch: ")+id+map.signature);}
  cache.emplace(id,method);return method;
 }
 jfieldID Field(const char* id,bool isStatic=false){
  auto& cache=isStatic?staticFields:fields;
  auto found=cache.find(id);if(found!=cache.end())return found->second;
  const auto& map=Map(id);jclass type=Class(map.owner);auto field=isStatic?e->GetStaticFieldID(type,id,map.signature):e->GetFieldID(type,id,map.signature);
  if(e->ExceptionCheck()||!field){e->ExceptionClear();throw std::runtime_error(std::string("Field mismatch: ")+id+map.signature);}
  cache.emplace(id,field);return field;
 }
 jobject Object(jobject object,const char* id){auto field=Field(id);auto result=e->GetObjectField(object,field);Check();return result;}
 jobject Static(const char* id){const auto& map=Map(id);auto field=Field(id,true);auto result=e->GetStaticObjectField(Class(map.owner),field);Check();return result;}
 template<class... A>jobject Call(jobject object,const char* id,A... args){auto method=Method(id);auto result=e->CallObjectMethod(object,method,args...);Check();return result;}
 template<class... A>void Void(jobject object,const char* id,A... args){auto method=Method(id);e->CallVoidMethod(object,method,args...);Check();}
 template<class... A>bool Bool(jobject object,const char* id,A... args){auto method=Method(id);bool result=e->CallBooleanMethod(object,method,args...)!=0;Check();return result;}
 template<class... A>float Float(jobject object,const char* id,A... args){auto method=Method(id);float result=e->CallFloatMethod(object,method,args...);Check();return result;}
 template<class... A>int Int(jobject object,const char* id,A... args){auto method=Method(id);int result=e->CallIntMethod(object,method,args...);Check();return result;}
 template<class... A>double Double(jobject object,const char* id,A... args){auto method=Method(id);double result=e->CallDoubleMethod(object,method,args...);Check();return result;}
 double DField(jobject object,const char* id){auto field=Field(id);double result=e->GetDoubleField(object,field);Check();return result;}
 float FField(jobject object,const char* id){auto field=Field(id);float result=e->GetFloatField(object,field);Check();return result;}
 int IField(jobject object,const char* id){auto field=Field(id);int result=e->GetIntField(object,field);Check();return result;}
 bool BField(jobject object,const char* id){auto field=Field(id);bool result=e->GetBooleanField(object,field)!=0;Check();return result;}
 void SetIField(jobject object,const char* id,int value){auto field=Field(id);e->SetIntField(object,field,value);Check();}
 void SetBField(jobject object,const char* id,bool value){auto field=Field(id);e->SetBooleanField(object,field,value?JNI_TRUE:JNI_FALSE);Check();}
 bool Is(jobject object,const char* name){return object&&e->IsInstanceOf(object,Class(name));}
 bool Same(jobject a,jobject b){return e->IsSameObject(a,b)!=0;}
 jobject Minecraft(){auto method=Method("method_1551",true);auto result=e->CallStaticObjectMethod(Class("net/minecraft/class_310"),method);Check();return result;}
 jobject InventoryScreen(jobject player){
  jclass type=Class("net/minecraft/class_490");
  static jmethodID init=nullptr;
  if(!init){init=e->GetMethodID(type,"<init>","(Lnet/minecraft/class_1657;)V");Check();}
  auto result=e->NewObject(type,init,player);Check();return result;
 }
 std::string Name(jobject entity){
  auto text=Call(entity,"method_5477");
  jclass type=Class("net/minecraft/class_2561");
  static jmethodID getString=nullptr;
  if(!getString){getString=e->GetMethodID(type,"getString","()Ljava/lang/String;");Check();}
  jstring string=(jstring)e->CallObjectMethod(text,getString);Check();if(!string)return {};const char* utf=e->GetStringUTFChars(string,nullptr);Check();std::string result=utf?utf:"";if(utf)e->ReleaseStringUTFChars(string,utf);return result;
 }
};
struct LocalFrame {Jvm& j;bool pushed=false;explicit LocalFrame(Jvm& vm):j(vm){if(j.e->PushLocalFrame(4096)!=JNI_OK)throw std::runtime_error("JNI local frame allocation failed");pushed=true;}~LocalFrame(){if(pushed)j.e->PopLocalFrame(nullptr);}};
}
