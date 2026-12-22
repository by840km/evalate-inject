#include "visuals.h"
#include "jvm_bridge.h"
#include "client.h"
#include "combat.h"
#include "menu.h"
#include "menu_widgets.h"
#include "menu_icons.h"
#include "combat_logic.h"
#include "imgui.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace Visuals {
namespace {
using Combat::Jvm;
using Combat::LocalFrame;
using Combat::Pi;
using Combat::Vec3;
constexpr double NearPlane=.05;
Jvm j;

template<class T>T& Value(Client::Module& module,const char* id){return std::get<T>(module.Get(id).value);}
bool B(Client::Module& m,const char* id){return Value<bool>(m,id);}
float N(Client::Module& m,const char* id){return Value<float>(m,id);}
int Mode(Client::Module& m,const char* id){return Value<Client::Choice>(m,id).selected;}

Vec3 Vector(jobject object){return {j.DField(object,"field_1352"),j.DField(object,"field_1351"),j.DField(object,"field_1350")};}
Vec3 Position(jobject entity){return {j.Double(entity,"method_23317"),j.Double(entity,"method_23318"),j.Double(entity,"method_23321")};}

struct Jdk {
 jmethodID iterator=nullptr,hasNext=nullptr,next=nullptr,getString=nullptr,texViewTexture=nullptr;
 void Ready(){
  if(getString)return;
  jclass iterable=j.Class("java/lang/Iterable");iterator=j.e->GetMethodID(iterable,"iterator","()Ljava/util/Iterator;");
  jclass cursor=j.Class("java/util/Iterator");hasNext=j.e->GetMethodID(cursor,"hasNext","()Z");next=j.e->GetMethodID(cursor,"next","()Ljava/lang/Object;");
  jclass text=j.Class("net/minecraft/class_2561");getString=j.e->GetMethodID(text,"getString","()Ljava/lang/String;");
  jclass texView=j.Class("com/mojang/blaze3d/textures/GpuTextureView");texViewTexture=j.e->GetMethodID(texView,"texture","()Lcom/mojang/blaze3d/textures/GpuTexture;");
  j.Check();
 }
};
Jdk jdk;

bool IsHexChar(unsigned char ch){
 return (ch>='0'&&ch<='9')||(ch>='a'&&ch<='f')||(ch>='A'&&ch<='F');
}

std::string StripFormatting(const std::string& input){
 std::string out;out.reserve(input.size());
 for(size_t i=0;i<input.size();++i){
  unsigned char c=(unsigned char)input[i];
  if(c==0xC2&&i+1<input.size()&&(unsigned char)input[i+1]==0xA7){
   if(i+2<input.size()&&input[i+2]=='#'&&i+8<input.size()){
    bool hex=true;for(size_t k=3;k<=8;++k)if(!IsHexChar((unsigned char)input[i+k])){hex=false;break;}
    if(hex){i+=8;continue;}
   }
   if(i+2<input.size())i+=2;
   else ++i;
   continue;
  }
  if(c=='&'&&i+1<input.size()){
   unsigned char next=(unsigned char)input[i+1];
   if(next=='#'&&i+7<input.size()){
    bool hex=true;for(size_t k=2;k<=7;++k)if(!IsHexChar((unsigned char)input[i+k])){hex=false;break;}
    if(hex){i+=7;continue;}
   }
   if((next>='0'&&next<='9')||(next>='a'&&next<='f')||(next>='A'&&next<='F')||
      (next>='k'&&next<='o')||(next>='K'&&next<='O')||next=='r'||next=='R'||next=='x'||next=='X'){
    ++i;
    continue;
   }
  }

  if((c==0xEE||c==0xEF)&&i+2<input.size()){
   unsigned char b1=(unsigned char)input[i+1],b2=(unsigned char)input[i+2];
   if((b1&0xC0)==0x80&&(b2&0xC0)==0x80){
    uint32_t cp=((uint32_t)(c&0x0F)<<12)|((uint32_t)(b1&0x3F)<<6)|(uint32_t)(b2&0x3F);
    if(cp>=0xE000&&cp<=0xF8FF){i+=2;continue;}
   }
  }
  out.push_back((char)c);
 }
 while(!out.empty()&&(unsigned char)out.front()<=' ')out.erase(out.begin());
 while(!out.empty()&&(unsigned char)out.back()<=' ')out.pop_back();

 if(out.size()>=3&&out.compare(0,3,"fff")==0&&(out.size()==3||(unsigned char)out[3]<=' '||(unsigned char)out[3]>=0x80)){
  out.erase(0,3);
  while(!out.empty()&&(unsigned char)out.front()<=' ')out.erase(out.begin());
 }
 if(out.size()>=3&&out.compare(out.size()-3,3,"fff")==0&&(out.size()==3||(unsigned char)out[out.size()-4]<=' '||(unsigned char)out[out.size()-4]>=0x80)){
  out.erase(out.size()-3);
  while(!out.empty()&&(unsigned char)out.back()<=' ')out.pop_back();
 }
 return out;
}

std::string Component(jobject text){
 if(!text)return {};
 jstring string=(jstring)j.e->CallObjectMethod(text,jdk.getString);j.Check();
 if(!string)return {};
 const char* utf=j.e->GetStringUTFChars(string,nullptr);if(!utf)return {};
 std::string result=StripFormatting(utf);
 j.e->ReleaseStringUTFChars(string,utf);
 return result;
}

std::string ItemName(jobject stack){
 if(!stack||j.Bool(stack,"method_7960"))return {};
 return Component(j.Call(stack,"method_7964"));
}

std::string ItemKey(jobject stack){
 if(!stack||j.Bool(stack,"method_7960"))return {};
 jobject item=j.Call(stack,"method_7909");
 if(!item)return {};
 jstring key=(jstring)j.Call(item,"method_7876");
 if(!key)return {};
 const char* utf=j.e->GetStringUTFChars(key,nullptr);if(!utf)return {};
 std::string out(utf);
 j.e->ReleaseStringUTFChars(key,utf);
 return out;
}

int ArmorMaterialRow(const std::string& key){
 if(key.find("_helmet")==std::string::npos&&key.find("_chestplate")==std::string::npos&&
    key.find("_leggings")==std::string::npos&&key.find("_boots")==std::string::npos){
  if(key.find("turtle_helmet")!=std::string::npos)return 4;
  return -1;
 }
 if(key.find("netherite")!=std::string::npos)return 0;
 if(key.find("diamond")!=std::string::npos)return 1;
 if(key.find("iron")!=std::string::npos)return 2;
 if(key.find("golden")!=std::string::npos||key.find("gold")!=std::string::npos)return 3;
 if(key.find("chainmail")!=std::string::npos)return 4;
 if(key.find("leather")!=std::string::npos)return 5;
 return -1;
}

ImU32 MaterialColor(const std::string& key){
 if(key.find("netherite")!=std::string::npos)return IM_COL32(118,104,116,255);
 if(key.find("diamond")!=std::string::npos)return IM_COL32(78,232,226,255);
 if(key.find("iron")!=std::string::npos)return IM_COL32(220,224,230,255);
 if(key.find("golden")!=std::string::npos||key.find("gold")!=std::string::npos)return IM_COL32(246,210,74,255);
 if(key.find("stone")!=std::string::npos)return IM_COL32(158,158,164,255);
 if(key.find("wooden")!=std::string::npos||key.find("wood")!=std::string::npos)return IM_COL32(182,132,76,255);
 return IM_COL32(205,210,220,255);
}

void DrawItemIcon(ImDrawList* draw,ImVec2 c,const std::string& key,float sz){
 float r=sz*.46f;
 if(key.find("sword")!=std::string::npos){
  ImU32 mat=MaterialColor(key);
  draw->AddLine(ImVec2(c.x-r*.85f,c.y+r*.85f),ImVec2(c.x-r*.25f,c.y+r*.25f),IM_COL32(138,94,52,255),std::max(1.8f,sz*.13f));
  draw->AddLine(ImVec2(c.x-r*.55f,c.y-r*.05f),ImVec2(c.x+r*.05f,c.y+r*.55f),IM_COL32(160,164,172,255),std::max(1.8f,sz*.13f));
  draw->AddLine(ImVec2(c.x-r*.25f,c.y+r*.25f),ImVec2(c.x+r*.85f,c.y-r*.85f),mat,std::max(2.2f,sz*.17f));
  return;
 }
 if(key.find("_axe")!=std::string::npos||key.find("_pickaxe")!=std::string::npos||key.find("_shovel")!=std::string::npos){
  ImU32 mat=MaterialColor(key);
  draw->AddLine(ImVec2(c.x-r*.8f,c.y+r*.8f),ImVec2(c.x+r*.45f,c.y-r*.45f),IM_COL32(138,94,52,255),std::max(1.6f,sz*.12f));
  if(key.find("_axe")!=std::string::npos){
   draw->AddQuadFilled(ImVec2(c.x+r*.05f,c.y-r*.85f),ImVec2(c.x+r*.8f,c.y-r*.55f),ImVec2(c.x+r*.65f,c.y+r*.1f),ImVec2(c.x+r*.1f,c.y-r*.2f),mat);
  }else if(key.find("_pickaxe")!=std::string::npos){
   draw->AddLine(ImVec2(c.x-r*.2f,c.y-r*.8f),ImVec2(c.x+r*.8f,c.y+r*.2f),mat,std::max(2.2f,sz*.16f));
  }else{
   draw->AddCircleFilled(ImVec2(c.x+r*.55f,c.y-r*.55f),r*.34f,mat,12);
  }
  return;
 }
 if(key.find("potion")!=std::string::npos||key.find("experience_bottle")!=std::string::npos){
  ImU32 liq=key.find("experience")!=std::string::npos?IM_COL32(150,235,90,255):IM_COL32(204,96,216,255);
  draw->AddCircleFilled(ImVec2(c.x,c.y+r*.22f),r*.62f,liq,14);
  draw->AddCircle(ImVec2(c.x,c.y+r*.22f),r*.62f,IM_COL32(215,232,248,220),14,1.3f);
  draw->AddRectFilled(ImVec2(c.x-r*.24f,c.y-r*.65f),ImVec2(c.x+r*.24f,c.y-r*.28f),IM_COL32(215,232,248,220),1.5f);
  draw->AddRectFilled(ImVec2(c.x-r*.18f,c.y-r*.85f),ImVec2(c.x+r*.18f,c.y-r*.62f),IM_COL32(170,120,76,255),1.f);
  return;
 }
 if(key.find("totem")!=std::string::npos){
  draw->AddRectFilled(ImVec2(c.x-r*.38f,c.y-r*.55f),ImVec2(c.x+r*.38f,c.y+r*.75f),IM_COL32(244,202,68,255),2.f);
  draw->AddRectFilled(ImVec2(c.x-r*.82f,c.y-r*.18f),ImVec2(c.x+r*.82f,c.y+r*.15f),IM_COL32(228,176,48,255),2.f);
  draw->AddRectFilled(ImVec2(c.x-r*.22f,c.y-r*.38f),ImVec2(c.x-r*.05f,c.y-r*.20f),IM_COL32(72,226,112,255));
  draw->AddRectFilled(ImVec2(c.x+r*.05f,c.y-r*.38f),ImVec2(c.x+r*.22f,c.y-r*.20f),IM_COL32(72,226,112,255));
  return;
 }
 if(key.find("golden_apple")!=std::string::npos){
  draw->AddCircleFilled(ImVec2(c.x,c.y+r*.15f),r*.68f,IM_COL32(248,204,64,255),16);
  if(key.find("enchanted")!=std::string::npos)draw->AddCircle(ImVec2(c.x,c.y+r*.15f),r*.74f,IM_COL32(188,116,255,220),16,1.4f);
  draw->AddLine(ImVec2(c.x,c.y-r*.45f),ImVec2(c.x+r*.18f,c.y-r*.85f),IM_COL32(130,90,48,255),1.6f);
  draw->AddCircleFilled(ImVec2(c.x+r*.28f,c.y-r*.62f),r*.2f,IM_COL32(102,196,92,255),8);
  return;
 }
 if(key.find("ender_pearl")!=std::string::npos){
  draw->AddCircleFilled(c,r*.7f,IM_COL32(20,104,108,255),16);
  draw->AddCircleFilled(ImVec2(c.x-r*.16f,c.y-r*.16f),r*.34f,IM_COL32(78,236,214,255),12);
  return;
 }
 if(key.find("shield")!=std::string::npos){
  draw->AddRectFilled(ImVec2(c.x-r*.58f,c.y-r*.78f),ImVec2(c.x+r*.58f,c.y+r*.78f),IM_COL32(146,102,58,255),2.5f);
  draw->AddRect(ImVec2(c.x-r*.58f,c.y-r*.78f),ImVec2(c.x+r*.58f,c.y+r*.78f),IM_COL32(198,204,212,255),2.5f,0,1.6f);
  return;
 }
 if(key.find("bow")!=std::string::npos||key.find("trident")!=std::string::npos){
  ImU32 col=key.find("trident")!=std::string::npos?IM_COL32(78,224,204,255):IM_COL32(174,126,72,255);
  draw->AddLine(ImVec2(c.x-r*.7f,c.y+r*.7f),ImVec2(c.x+r*.7f,c.y-r*.7f),col,std::max(1.8f,sz*.14f));
  draw->AddCircle(c,r*.6f,col,12,1.4f);
  return;
 }
 int armorRow=ArmorMaterialRow(key);
 if(armorRow>=0&&MenuUi::HasMcTextures()){
  int col=key.find("_helmet")!=std::string::npos?0:(key.find("_chestplate")!=std::string::npos?1:(key.find("_leggings")!=std::string::npos?2:3));
  draw->AddImage(MenuUi::ArmorAtlasTexture(),ImVec2(c.x-r,c.y-r),ImVec2(c.x+r,c.y+r),
   ImVec2(col/4.f,armorRow/6.f),ImVec2((col+1)/4.f,(armorRow+1)/6.f),IM_COL32_WHITE);
  return;
 }
 MenuUi::DrawIcon(draw,c,MenuUi::IconSparkle,IM_COL32(236,198,108,255),sz);
}

struct CachedSprite {
 bool valid=false;
 int glId=0;
 ImVec2 uv0{},uv1{};
};
std::unordered_map<std::string,CachedSprite> spriteCache;

bool QueryAtlasSprite(jobject texMgr,const char* atlasField,const std::string& ns,const std::string& path,CachedSprite& out){
 jobject atlasId=j.Static(atlasField);
 if(!atlasId)return false;
 jobject tex=j.Call(texMgr,"method_4619",atlasId);
 if(!tex||!j.Is(tex,"net/minecraft/class_1059"))return false;
 jobject gpuTex=j.Object(tex,"field_56974");
 if(!gpuTex||!j.Is(gpuTex,"net/minecraft/class_10868"))return false;
 int glId=j.Int(gpuTex,"method_68427");
 if(glId<=0)return false;
 jclass idCls=j.Class("net/minecraft/class_2960");
 static jmethodID ofMethod=nullptr;
 if(!ofMethod){ofMethod=j.e->GetStaticMethodID(idCls,"method_60655","(Ljava/lang/String;Ljava/lang/String;)Lnet/minecraft/class_2960;");j.Check();}
 jstring jNs=j.e->NewStringUTF(ns.c_str());
 jstring jPath=j.e->NewStringUTF(path.c_str());
 jobject spriteId=j.e->CallStaticObjectMethod(idCls,ofMethod,jNs,jPath);j.Check();
 if(!spriteId)return false;
 jobject sprite=j.Call(tex,"method_4608",spriteId);
 jobject missing=j.Call(tex,"method_73023");
 if(!sprite||(missing&&j.Same(sprite,missing)))return false;
 out.valid=true;
 out.glId=glId;
 out.uv0=ImVec2(j.Float(sprite,"method_4594"),j.Float(sprite,"method_4593"));
 out.uv1=ImVec2(j.Float(sprite,"method_4577"),j.Float(sprite,"method_4575"));
 return true;
}

void DrawRealItemIcon(ImDrawList* draw,jobject mc,ImVec2 c,const std::string& itemKey,float sz){
 if(!itemKey.empty()){
  auto it=spriteCache.find(itemKey);
  if(it==spriteCache.end()){
   CachedSprite cached{};
   try{
    size_t dot1=itemKey.find('.');
    size_t dot2=dot1!=std::string::npos?itemKey.find('.',dot1+1):std::string::npos;
    if(dot1!=std::string::npos&&dot2!=std::string::npos){
     std::string prefix=itemKey.substr(0,dot1);
     std::string ns=itemKey.substr(dot1+1,dot2-dot1-1);
     std::string name=itemKey.substr(dot2+1);
     jobject texMgr=mc?j.Call(mc,"method_1531"):nullptr;
     if(texMgr){
      if(prefix=="block"){
       if(!QueryAtlasSprite(texMgr,"field_5275",ns,"block/"+name,cached))
        QueryAtlasSprite(texMgr,"field_64467",ns,"item/"+name,cached);
      }else{
       if(!QueryAtlasSprite(texMgr,"field_64467",ns,"item/"+name,cached))
        QueryAtlasSprite(texMgr,"field_5275",ns,"block/"+name,cached);
      }
     }
    }
   }catch(...){cached=CachedSprite{};}
   it=spriteCache.emplace(itemKey,cached).first;
  }
  if(it->second.valid&&it->second.glId>0){
   float r=sz*.5f;
   draw->AddImage((ImTextureID)(intptr_t)it->second.glId,ImVec2(c.x-r,c.y-r),ImVec2(c.x+r,c.y+r),it->second.uv0,it->second.uv1,IM_COL32_WHITE);
   return;
  }
 }
 DrawItemIcon(draw,c,itemKey,sz);
}

ImU32 WithAlpha(ImU32 color,float factor){
 return (color&~IM_COL32_A_MASK)|(ImU32(((color>>IM_COL32_A_SHIFT)&255)*std::clamp(factor,0.f,1.f))<<IM_COL32_A_SHIFT);
}

struct View {
 Vec3 position;float yaw=0,pitch=0,fov=70,width=0,height=0;
 bool bobActive=false;
 double bobTx=0,bobTy=0,bobCosZ=1,bobSinZ=0,bobCosX=1,bobSinX=0;
 void Setup(const Vec3& camera,float yawDegrees,float pitchDegrees,float fovDegrees,float w,float h){
  position=camera;yaw=yawDegrees;pitch=pitchDegrees;fov=fovDegrees>1.f&&fovDegrees<179.f?fovDegrees:70.f;width=w;height=h;
  bobActive=false;
 }
 void SetBob(double g,double h){
  bobActive=true;
  bobTx=std::sin(g*Pi)*h*0.5;
  bobTy=-std::abs(std::cos(g*Pi)*h);
  double rz=std::sin(g*Pi)*h*3.0*Pi/180.0;
  double rx=std::abs(std::cos(g*Pi-0.2)*h)*5.0*Pi/180.0;
  bobCosZ=std::cos(rz);bobSinZ=std::sin(rz);
  bobCosX=std::cos(rx);bobSinX=std::sin(rx);
 }
 Vec3 ToView(const Vec3& world)const{
  double x=world.x-position.x,y=world.y-position.y,z=world.z-position.z;
  double yawRad=(yaw+180.0)*Pi/180.0,cy=std::cos(yawRad),sy=std::sin(yawRad);
  double x1=cy*x+sy*z,z1=-sy*x+cy*z;
  double pitchRad=pitch*Pi/180.0,cp=std::cos(pitchRad),sp=std::sin(pitchRad);
  Vec3 v{x1,cp*y-sp*z1,sp*y+cp*z1};
  if(bobActive){
   double y1=bobCosX*v.y-bobSinX*v.z,z2=bobSinX*v.y+bobCosX*v.z;
   double x2=bobCosZ*v.x-bobSinZ*y1,y2=bobSinZ*v.x+bobCosZ*y1;
   return {x2+bobTx,y2+bobTy,z2};
  }
  return v;
 }
 bool ProjectView(const Vec3& view,ImVec2& out)const{
  if(view.z>=-NearPlane)return false;
  double f=1.0/std::tan(fov*Pi/360.0),aspect=width/height,w=-view.z;
  double ndcX=f/aspect*view.x/w,ndcY=f*view.y/w;
  out=ImVec2((float)((ndcX*.5+.5)*width),(float)((1.0-(ndcY*.5+.5))*height));
  return true;
 }
 bool Project(const Vec3& world,ImVec2& out)const{return ProjectView(ToView(world),out);}
 bool Clip(const Vec3& a,const Vec3& b,Vec3& outA,Vec3& outB)const{
  bool inA=a.z<-NearPlane,inB=b.z<-NearPlane;
  if(!inA&&!inB)return false;
  outA=a;outB=b;
  if(inA!=inB){
   double t=(-NearPlane-a.z)/(b.z-a.z);Vec3 cut=a+(b-a)*t;
   if(inA)outB=cut;else outA=cut;
  }
  return true;
 }
};

const int Edges[12][2]={{0,1},{0,2},{0,4},{1,3},{1,5},{2,3},{2,6},{3,7},{4,5},{4,6},{5,7},{6,7}};
const int Faces[6][4]={{0,2,6,4},{1,3,7,5},{0,1,5,4},{2,3,7,6},{0,1,3,2},{4,5,7,6}};

void DrawEsp2D(ImDrawList* draw,const View& view,const Vec3 corners[8],ImU32 color,float thickness){
 Vec3 origin[8];for(int i=0;i<8;++i)origin[i]=view.ToView(corners[i]);
 ImVec2 low(std::numeric_limits<float>::max(),std::numeric_limits<float>::max());
 ImVec2 high(-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max());
 bool any=false;
 for(const auto& edge:Edges){
  Vec3 a,b;if(!view.Clip(origin[edge[0]],origin[edge[1]],a,b))continue;
  ImVec2 pa,pb;if(!view.ProjectView(a,pa)||!view.ProjectView(b,pb))continue;
  any=true;
  low.x=std::min({low.x,pa.x,pb.x});low.y=std::min({low.y,pa.y,pb.y});
  high.x=std::max({high.x,pa.x,pb.x});high.y=std::max({high.y,pa.y,pb.y});
 }
 if(!any)return;
 float w=high.x-low.x,h=high.y-low.y;if(w<2.f||h<2.f)return;
 draw->AddRect(low,high,WithAlpha(color,.45f),0.f,0,thickness);
 float length=std::min(18.f,std::min(w,h)*.28f),t=thickness+1.f;
 const ImVec2 tl(low.x,low.y),tr(high.x,low.y),bl(low.x,high.y),br(high.x,high.y);
 draw->AddLine(tl,ImVec2(tl.x+length,tl.y),color,t);draw->AddLine(tl,ImVec2(tl.x,tl.y+length),color,t);
 draw->AddLine(tr,ImVec2(tr.x-length,tr.y),color,t);draw->AddLine(tr,ImVec2(tr.x,tr.y+length),color,t);
 draw->AddLine(bl,ImVec2(bl.x+length,bl.y),color,t);draw->AddLine(bl,ImVec2(bl.x,bl.y-length),color,t);
 draw->AddLine(br,ImVec2(br.x-length,br.y),color,t);draw->AddLine(br,ImVec2(br.x,br.y-length),color,t);
}

void DrawEsp3D(ImDrawList* draw,const View& view,const Vec3 corners[8],ImU32 color,float thickness,bool volume){
 Vec3 origin[8];for(int i=0;i<8;++i)origin[i]=view.ToView(corners[i]);
 if(volume){
  ImU32 fill=WithAlpha(color,.14f);
  for(const auto& face:Faces){
   ImVec2 points[4];bool visible=true;
   for(int k=0;k<4;++k)if(!view.ProjectView(origin[face[k]],points[k])){visible=false;break;}
   if(visible)draw->AddConvexPolyFilled(points,4,fill);
  }
 }
 for(const auto& edge:Edges){
  Vec3 a,b;if(!view.Clip(origin[edge[0]],origin[edge[1]],a,b))continue;
  ImVec2 pa,pb;if(!view.ProjectView(a,pa)||!view.ProjectView(b,pb))continue;
  draw->AddLine(pa,pb,color,thickness);
 }
}

struct PillSegment {std::string text;ImU32 color;jobject style=nullptr;};

ImU32 LegacyCodeColor(unsigned char code,ImU32 fallback){
 switch(code){
  case '0':return IM_COL32(30,30,34,255);
  case '1':return IM_COL32(60,90,210,255);
  case '2':return IM_COL32(60,185,80,255);
  case '3':return IM_COL32(60,185,185,255);
  case '4':return IM_COL32(210,60,60,255);
  case '5':return IM_COL32(180,75,205,255);
  case '6':return IM_COL32(245,175,60,255);
  case '7':return IM_COL32(180,180,188,255);
  case '8':return IM_COL32(115,115,125,255);
  case '9':return IM_COL32(95,125,255,255);
  case 'a':case 'A':return IM_COL32(105,235,105,255);
  case 'b':case 'B':return IM_COL32(105,235,235,255);
  case 'c':case 'C':return IM_COL32(245,105,105,255);
  case 'd':case 'D':return IM_COL32(245,115,245,255);
  case 'e':case 'E':return IM_COL32(245,235,105,255);
  case 'f':case 'F':case 'r':case 'R':return IM_COL32(245,245,247,255);
  default:return fallback;
 }
}

int HexDigit(unsigned char c){
 if(c>='0'&&c<='9')return c-'0';
 if(c>='a'&&c<='f')return 10+(c-'a');
 if(c>='A'&&c<='F')return 10+(c-'A');
 return -1;
}

void AppendFormattedRuns(const std::string& raw,ImU32 baseColor,jobject style,std::vector<PillSegment>& out){
 ImU32 curColor=baseColor;
 std::string buf;
 auto flush=[&](){
  if(!buf.empty()){out.push_back({std::move(buf),curColor,style});buf.clear();}
 };
 for(size_t i=0;i<raw.size();++i){
  unsigned char c=(unsigned char)raw[i];
  if(c==0xC2&&i+1<raw.size()&&(unsigned char)raw[i+1]==0xA7&&i+2<raw.size()){
   unsigned char code=(unsigned char)raw[i+2];
   if(code=='#'&&i+8<raw.size()){
    bool ok=true;int rgb[6]{};
    for(int k=0;k<6;++k){rgb[k]=HexDigit((unsigned char)raw[i+3+k]);if(rgb[k]<0){ok=false;break;}}
    if(ok){
     flush();
     curColor=IM_COL32((rgb[0]<<4)|rgb[1],(rgb[2]<<4)|rgb[3],(rgb[4]<<4)|rgb[5],255);
     i+=8;continue;
    }
   }
   flush();
   curColor=LegacyCodeColor(code,curColor);
   i+=2;continue;
  }
  buf.push_back((char)c);
 }
 flush();
}

void CollectDisplaySpans(jobject textObj,ImU32 inheritedColor,std::vector<PillSegment>& out,int depth=0){
 if(!textObj||depth>6)return;
 ImU32 color=inheritedColor;
 jobject style=j.Call(textObj,"method_10866");
 if(style){
  jobject tc=j.Call(style,"method_10973");
  if(tc){
   int rgb=j.Int(tc,"method_27716");
   color=IM_COL32((rgb>>16)&0xFF,(rgb>>8)&0xFF,rgb&0xFF,255);
  }
 }
 jobject own=j.Call(textObj,"method_27662");
 if(own){
  jstring jstr=(jstring)j.e->CallObjectMethod(own,jdk.getString);j.Check();
  if(jstr){
   const char* utf=j.e->GetStringUTFChars(jstr,nullptr);
   if(utf){
    if(*utf)AppendFormattedRuns(utf,color,style,out);
    j.e->ReleaseStringUTFChars(jstr,utf);
   }
   j.e->DeleteLocalRef(jstr);
  }
 }
 jobject siblings=j.Call(textObj,"method_10855");
 if(siblings){
  jobject it=j.e->CallObjectMethod(siblings,jdk.iterator);j.Check();
  if(it){
   for(int n=0;n<64&&j.e->CallBooleanMethod(it,jdk.hasNext);++n){
    jobject child=j.e->CallObjectMethod(it,jdk.next);j.Check();
    if(child){
     CollectDisplaySpans(child,color,out,depth+1);
     j.e->DeleteLocalRef(child);
    }
   }
   j.e->DeleteLocalRef(it);
  }
 }
}

bool DecodeUtf8(const std::string& s,size_t& idx,uint32_t& cp,size_t& len){
 if(idx>=s.size())return false;
 unsigned char c=(unsigned char)s[idx];
 if(c<0x80){cp=c;len=1;return true;}
 if((c&0xE0)==0xC0&&idx+1<s.size()){cp=((uint32_t)(c&0x1F)<<6)|((unsigned char)s[idx+1]&0x3F);len=2;return true;}
 if((c&0xF0)==0xE0&&idx+2<s.size()){cp=((uint32_t)(c&0x0F)<<12)|(((uint32_t)((unsigned char)s[idx+1]&0x3F))<<6)|((unsigned char)s[idx+2]&0x3F);len=3;return true;}
 if((c&0xF8)==0xF0&&idx+3<s.size()){cp=((uint32_t)(c&0x07)<<18)|(((uint32_t)((unsigned char)s[idx+1]&0x3F))<<12)|(((uint32_t)((unsigned char)s[idx+2]&0x3F))<<6)|((unsigned char)s[idx+3]&0x3F);len=4;return true;}
 cp=c;len=1;return true;
}

struct GlyphChunk {
 bool isMcGlyph=false;
 std::string text;
 ImU32 color=IM_COL32_WHITE;
 unsigned int glTex=0;
 ImVec2 uv0{},uv1{};
 float width=0.f;
};

void BuildGlyphChunks(jobject mc,ImFont* font,float fontSize,const PillSegment& seg,std::vector<GlyphChunk>& chunks){
 jobject tr=mc?j.Object(mc,"field_1772"):nullptr;
 std::string textRun;
 auto flushText=[&](){
  if(textRun.empty())return;
  float w=font->CalcTextSizeA(fontSize,FLT_MAX,0.f,textRun.c_str()).x;
  chunks.push_back({false,std::move(textRun),seg.color,0,{},{},w});
  textRun.clear();
 };
 for(size_t i=0;i<seg.text.size();){
  uint32_t cp=0;size_t len=1;
  DecodeUtf8(seg.text,i,cp,len);
  bool isPua=(cp>=0xE000&&cp<=0xF8FF);
  bool missingInFont=(cp>0x7F&&!font->IsGlyphInFont((ImWchar)cp));
  if((isPua||missingInFont)&&tr&&seg.style){
   try{
    jobject glyph=j.Call(tr,"method_72731",(jint)cp,seg.style);
    if(glyph&&j.Is(glyph,"net/minecraft/class_382")){
     jobject tv=j.Object(glyph,"field_60569");
     jobject gpuTex=tv?j.e->CallObjectMethod(tv,jdk.texViewTexture):nullptr;
     j.Check();
     if(gpuTex){
      unsigned int tid=(unsigned int)j.Int(gpuTex,"method_68427");
      if(tid!=0){
       float u0=j.FField(glyph,"field_2276"),u1=j.FField(glyph,"field_2275");
       float v0=j.FField(glyph,"field_2274"),v1=j.FField(glyph,"field_2273");
       flushText();
       float gw=fontSize*1.05f;
       chunks.push_back({true,{},isPua?IM_COL32_WHITE:seg.color,tid,ImVec2(u0,v0),ImVec2(u1,v1),gw});
       i+=len;
       continue;
      }
     }
    }
   }catch(...){}
  }
  textRun.append(seg.text,i,len);
  i+=len;
 }
 flushText();
}

void DrawPill(ImDrawList* draw,jobject mc,float centerX,float centerY,const std::vector<PillSegment>& segments,float fontSize,bool background,
 int leadingIcon=-1,ImU32 iconColor=0,ImU32 bgColor=IM_COL32(18,18,22,225),ImU32 borderColor=0,const std::vector<bool>* noSpaceAfter=nullptr){
 if(segments.empty())return;
 ImFont* font=MenuUi::FontFor(fontSize);
 float spaceW=font->CalcTextSizeA(fontSize,FLT_MAX,0.f,"  ").x;
 float iconW=leadingIcon>=0?(fontSize+6.f):0.f;
 float totalW=iconW,maxH=fontSize;
 std::vector<std::vector<GlyphChunk>> allChunks(segments.size());
 for(size_t i=0;i<segments.size();++i){
  BuildGlyphChunks(mc,font,fontSize,segments[i],allChunks[i]);
  for(const auto& ch:allChunks[i])totalW+=ch.width;
  if(i+1<segments.size()&&!(noSpaceAfter&&i<noSpaceAfter->size()&&(*noSpaceAfter)[i]))totalW+=spaceW;
 }
 float padX=8.f,padY=3.5f;
 float pillW=totalW+padX*2.f,pillH=maxH+padY*2.f;
 ImVec2 a(centerX-pillW*.5f,centerY-pillH*.5f),b(centerX+pillW*.5f,centerY+pillH*.5f);
 if(background){
  draw->AddRectFilled(a,b,bgColor,pillH*.5f);
  if(borderColor)draw->AddRect(a,b,borderColor,pillH*.5f,0,1.f);
 }
 float x=a.x+padX;
 if(leadingIcon>=0){
  MenuUi::DrawIcon(draw,ImVec2(x+fontSize*.5f,centerY),leadingIcon,iconColor,fontSize);
  x+=iconW;
 }
 for(size_t i=0;i<allChunks.size();++i){
  for(const auto& ch:allChunks[i]){
   if(ch.isMcGlyph){
    float half=fontSize*.52f;
    draw->AddImage((ImTextureID)(intptr_t)ch.glTex,ImVec2(x,centerY-half),ImVec2(x+ch.width,centerY+half),ch.uv0,ch.uv1,ch.color);
   }else{
    ImVec2 sz=font->CalcTextSizeA(fontSize,FLT_MAX,0.f,ch.text.c_str());
    draw->AddText(font,fontSize,ImVec2(x,centerY-sz.y*.5f),ch.color,ch.text.c_str());
   }
   x+=ch.width;
  }
  if(i+1<allChunks.size()&&!(noSpaceAfter&&i<noSpaceAfter->size()&&(*noSpaceAfter)[i]))x+=spaceW;
 }
}

bool IsFriendName(const std::string& nick){
 if(Client::State().IsFriend(nick))return true;
 size_t sp=nick.find_last_of(' ');
 return sp!=std::string::npos&&Client::State().IsFriend(nick.substr(sp+1));
}

void DrawNametag(ImDrawList* draw,const View& view,jobject mc,jobject entity,const Vec3& lo,const Vec3& hi,const Vec3& offset,jobject network,
 bool showHealth,bool showPing,bool showArmor,bool showHands,bool background){
 double centerX=(lo.x+hi.x)*.5+offset.x,centerZ=(lo.z+hi.z)*.5+offset.z;
 ImVec2 head,feet;

 if(!view.Project({centerX,hi.y+offset.y+0.25,centerZ},head))return;
 bool hasFeet=view.Project({centerX,lo.y+offset.y-0.08,centerZ},feet);

 std::vector<PillSegment> mainSegments;
 std::vector<bool> noSpaceAfter;
 std::string nick=StripFormatting(j.Name(entity));
 bool isFriend=!nick.empty()&&IsFriendName(nick);
 jobject displayText=j.Call(entity,"method_5476");
 if(displayText)CollectDisplaySpans(displayText,IM_COL32(245,245,247,255),mainSegments);
 if(mainSegments.empty()&&!nick.empty())mainSegments.push_back({nick,IM_COL32(245,245,247,255),nullptr});
 noSpaceAfter.assign(mainSegments.size(),true);
 if(!noSpaceAfter.empty())noSpaceAfter.back()=false;
 if(showHealth){
  char buf[32];std::snprintf(buf,sizeof(buf),"%.0fhp",j.Float(entity,"method_6032"));
  mainSegments.push_back({buf,IM_COL32(138,206,138,255),nullptr});
  noSpaceAfter.push_back(false);
 }
 if(showPing&&network){
  jobject uuid=j.Object(entity,"field_6021");
  if(uuid){
   jobject entry=j.Call(network,"method_2871",uuid);
   if(entry){
    int ping=j.Int(entry,"method_2959");
    if(ping>=0){char buf[32];std::snprintf(buf,sizeof(buf),"%d ping",ping);mainSegments.push_back({buf,IM_COL32(204,146,146,255),nullptr});noSpaceAfter.push_back(false);}
   }
  }
 }
 float pillCenterY=head.y-12.f;
 ImU32 pillBg=isFriend?IM_COL32(20,38,26,228):IM_COL32(18,18,22,225);
 ImU32 pillBorder=isFriend?IM_COL32(72,136,88,130):0;
 DrawPill(draw,mc,head.x,pillCenterY,mainSegments,12.5f,background,
  isFriend?MenuUi::IconFriend:-1,IM_COL32(102,178,118,255),pillBg,pillBorder,&noSpaceAfter);

 if(showArmor){
  static const char* const slots[4]={"field_6169","field_6174","field_6172","field_6166"};
  static const int icons[4]={MenuUi::IconHelmet,MenuUi::IconChestplate,MenuUi::IconLeggings,MenuUi::IconBoots};
  struct WornArmor {int col;int row;};
  std::vector<WornArmor> worn;
  for(int i=0;i<4;++i){
   jobject st=j.Call(entity,"method_6118",j.Static(slots[i]));
   if(!st||j.Bool(st,"method_7960"))continue;
   int row=ArmorMaterialRow(ItemKey(st));
   if(row<0)continue;
   worn.push_back({i,row});
  }
  if(!worn.empty()){
   float iconSz=14.f,gap=4.f,padX=8.f,padY=3.f;
   float pw=worn.size()*iconSz+(worn.size()-1)*gap+padX*2.f,ph=iconSz+padY*2.f;
   float cy=pillCenterY-24.f;
   ImVec2 a(head.x-pw*.5f,cy-ph*.5f),b(head.x+pw*.5f,cy+ph*.5f);
   if(background)draw->AddRectFilled(a,b,IM_COL32(18,18,22,225),ph*.5f);
   float ix=a.x+padX;
   if(MenuUi::HasMcTextures()){
    ImTextureRef armorRef=MenuUi::ArmorAtlasTexture();
    for(const auto& w:worn){
     draw->AddImage(armorRef,ImVec2(ix,cy-iconSz*.5f),ImVec2(ix+iconSz,cy+iconSz*.5f),
      ImVec2(w.col/4.f,w.row/6.f),ImVec2((w.col+1)/4.f,(w.row+1)/6.f),IM_COL32(255,255,255,255));
     ix+=iconSz+gap;
    }
   }else{
    for(const auto& w:worn){
     MenuUi::DrawIcon(draw,ImVec2(ix+iconSz*.5f,cy),icons[w.col],IM_COL32(140,210,255,255),iconSz);
     ix+=iconSz+gap;
    }
   }
  }
 }

 if(showHands&&hasFeet){
  jobject mainStack=j.Call(entity,"method_6047");
  jobject offStack=j.Call(entity,"method_6079");
  std::string mainHand=ItemName(mainStack),mainKey=mainHand.empty()?std::string():ItemKey(mainStack);
  std::string offHand=ItemName(offStack),offKey=offHand.empty()?std::string():ItemKey(offStack);
  if(!mainHand.empty()||!offHand.empty()){
   float fontSize=12.5f,iconSz=14.f,iconGap=5.f,padX=8.f,padY=3.5f;
   ImFont* font=MenuUi::FontFor(fontSize);
   float sepW=font->CalcTextSizeA(fontSize,FLT_MAX,0.f,"  |  ").x;
   ImVec2 szMain=!mainHand.empty()?font->CalcTextSizeA(fontSize,FLT_MAX,0.f,mainHand.c_str()):ImVec2(0,0);
   ImVec2 szOff=!offHand.empty()?font->CalcTextSizeA(fontSize,FLT_MAX,0.f,offHand.c_str()):ImVec2(0,0);
   float totalW=0.f,maxH=std::max(iconSz,std::max(szMain.y,szOff.y));
   if(!mainHand.empty())totalW+=iconSz+iconGap+szMain.x;
   if(!mainHand.empty()&&!offHand.empty())totalW+=sepW;
   if(!offHand.empty())totalW+=iconSz+iconGap+szOff.x;
   float pw=totalW+padX*2.f,ph=maxH+padY*2.f,cy=feet.y+12.f;
   ImVec2 a(feet.x-pw*.5f,cy-ph*.5f),b(feet.x+pw*.5f,cy+ph*.5f);
   if(background)draw->AddRectFilled(a,b,IM_COL32(18,18,22,225),ph*.5f);
   float x=a.x+padX;
   if(!mainHand.empty()){
    DrawRealItemIcon(draw,mc,ImVec2(x+iconSz*.5f,cy),mainKey,iconSz);
    x+=iconSz+iconGap;
    draw->AddText(font,fontSize,ImVec2(x,cy-szMain.y*.5f),IM_COL32(245,245,247,255),mainHand.c_str());
    x+=szMain.x;
   }
   if(!mainHand.empty()&&!offHand.empty()){
    draw->AddText(font,fontSize,ImVec2(x,cy-szMain.y*.5f),IM_COL32(150,150,160,255),"  |  ");
    x+=sepW;
   }
   if(!offHand.empty()){
    DrawRealItemIcon(draw,mc,ImVec2(x+iconSz*.5f,cy),offKey,iconSz);
    x+=iconSz+iconGap;
    draw->AddText(font,fontSize,ImVec2(x,cy-szOff.y*.5f),IM_COL32(245,245,247,255),offHand.c_str());
   }
  }
 }
}

void HideVanillaNametag(jobject world,jobject entity){
 try{
  jobject scoreboard=j.Call(world,"method_8428");
  if(!scoreboard)return;
  jobject never=j.Static("field_1435");
  jobject team=j.Call(entity,"method_5781");
  if(team){
   jobject rule=j.Call(team,"method_1203");
   if(!j.Same(rule,never))j.Void(team,"method_1145",never);
   return;
  }
  jstring teamName=j.e->NewStringUTF("__ev_nt");
  jobject nt=j.Call(scoreboard,"method_1164",teamName);
  if(!nt)nt=j.Call(scoreboard,"method_1171",teamName);
  if(nt){
   jobject rule=j.Call(nt,"method_1203");
   if(!j.Same(rule,never))j.Void(nt,"method_1145",never);
   std::string pname=j.Name(entity);
   if(!pname.empty()){
    jstring jname=j.e->NewStringUTF(pname.c_str());
    j.Bool(scoreboard,"method_1172",jname,nt);
    j.e->DeleteLocalRef(jname);
   }
  }
  j.e->DeleteLocalRef(teamName);
 }catch(...){}
}

void DrawWorld(jobject mc,jobject network){
 auto& app=Client::State();
 auto& esp=app.Get("esp");
 if(!esp.running)return;
 jobject player=j.Object(mc,"field_1724"),world=j.Object(mc,"field_1687");
 if(!player||!world)return;
 jobject renderer=j.Object(mc,"field_1773");if(!renderer)return;
 jobject camera=j.Call(renderer,"method_19418");if(!camera)return;
 ImVec2 display=ImGui::GetIO().DisplaySize;if(display.x<2.f||display.y<2.f)return;
 auto counter=j.Call(mc,"method_61966");float tickDelta=counter?j.Float(counter,"method_60637",JNI_TRUE):0.f;
 float fov=j.Float(renderer,"method_3196",camera,(jfloat)tickDelta,JNI_TRUE);
 View view;view.Setup(Vector(j.Call(camera,"method_71156")),j.Float(camera,"method_19330"),j.Float(camera,"method_19329"),fov,display.x,display.y);
 jobject options=j.Object(mc,"field_1690");
 if(options){
  jobject bobOpt=j.Call(options,"method_42448");
  jobject bobVal=bobOpt?j.Call(bobOpt,"method_41753"):nullptr;
  if(bobVal){
   jclass boolCls=j.Class("java/lang/Boolean");
   static jmethodID boolValMethod=nullptr;
   if(!boolValMethod){boolValMethod=j.e->GetMethodID(boolCls,"booleanValue","()Z");j.Check();}
   bool bobOn=j.e->CallBooleanMethod(bobVal,boolValMethod)!=0;j.Check();
   if(bobOn){
    jobject camEnt=j.Call(mc,"method_1560");
    if(j.Is(camEnt,"net/minecraft/class_742")){
     jobject bobState=j.Call(camEnt,"method_74192");
     if(bobState){
      float camDelta=j.Float(camera,"method_55437");
      view.SetBob(j.Float(bobState,"method_74205",camDelta),j.Float(bobState,"method_74204",camDelta));
     }
    }
   }
  }
 }

 ImDrawList* draw=ImGui::GetBackgroundDrawList();

 bool espPlayers=B(esp,"players"),espMobs=B(esp,"mobs"),espBoxes=B(esp,"boxes"),espVolume=B(esp,"volume");
 int espMode=Mode(esp,"mode");float espThickness=std::clamp(N(esp,"thickness"),1.f,5.f),espDistance=N(esp,"maxDistance");
 std::array<float,4> box=Value<std::array<float,4>>(esp,"boxColor");
 ImU32 boxColor=ImGui::ColorConvertFloat4ToU32(ImVec4(box[0],box[1],box[2],std::clamp(box[3],0.f,1.f)));
 bool tagsOn=B(esp,"nametags"),tagHealth=B(esp,"health"),tagPing=B(esp,"ping"),tagArmor=B(esp,"armor"),tagHands=B(esp,"hands"),tagBackground=B(esp,"background");

 jdk.Ready();
 Vec3 playerPosition=Position(player);
 jobject iterable=j.Call(world,"method_18112");if(!iterable)return;
 jobject cursor=j.e->CallObjectMethod(iterable,jdk.iterator);j.Check();if(!cursor)return;
 for(int scanned=0;scanned<2048;++scanned){
  bool hasNext=j.e->CallBooleanMethod(cursor,jdk.hasNext)!=0;j.Check();if(!hasNext)break;
  jobject entity=j.e->CallObjectMethod(cursor,jdk.next);j.Check();if(!entity)continue;
  {
   LocalFrame locals(j);
   if(j.Bool(entity,"method_5805")&&!j.Same(entity,player)&&!j.Bool(entity,"method_7325")){
    bool isPlayer=j.Is(entity,"net/minecraft/class_1657");
    bool isLiving=isPlayer||j.Is(entity,"net/minecraft/class_1309");
    Vec3 position=Position(entity);
    double distance=(position-playerPosition).Length();
    bool inRange=distance<=espDistance;
    bool wantEsp=inRange&&espBoxes&&(isPlayer?espPlayers:(isLiving&&espMobs));
    bool wantTag=inRange&&tagsOn&&isPlayer;
    if(wantEsp||wantTag){
     Vec3 offset=Vector(j.Call(entity,"method_30950",(jfloat)tickDelta))-position;
     jobject bb=j.Call(entity,"method_5829");
     Vec3 lo{j.DField(bb,"field_1323"),j.DField(bb,"field_1322"),j.DField(bb,"field_1321")};
     Vec3 hi{j.DField(bb,"field_1320"),j.DField(bb,"field_1325"),j.DField(bb,"field_1324")};
     if(wantEsp){
      Vec3 corners[8];
      for(int i=0;i<8;++i)corners[i]={(i&1?hi.x:lo.x)+offset.x,(i&2?hi.y:lo.y)+offset.y,(i&4?hi.z:lo.z)+offset.z};
      if(espMode==0)DrawEsp2D(draw,view,corners,boxColor,espThickness);
      else DrawEsp3D(draw,view,corners,boxColor,espThickness,espVolume);
     }
     if(wantTag){HideVanillaNametag(world,entity);DrawNametag(draw,view,mc,entity,lo,hi,offset,network,tagHealth,tagPing,tagArmor,tagHands,tagBackground);}
    }
   }
  }
  j.e->DeleteLocalRef(entity);j.Check();
 }
}
}

void Frame(){
 if(Menu::SafeMode()||Menu::IsVisible())return;
 auto& app=Client::State();
 if(!app.Get("esp").running&&!app.Get("target_esp").running&&!app.Get("ambience").running&&!app.Get("atmosphere").running)return;
 if(!j.TryConnect())return;
 try {
  LocalFrame locals(j);
  jobject mc=j.Minecraft();if(!mc)return;
  if(!j.Bool(mc,"method_18854"))return;
  jobject network=nullptr;try{network=j.Call(mc,"method_1562");}catch(...){network=nullptr;}
  DrawWorld(mc,network);
 }catch(...){
 }
}

void Shutdown(){
 spriteCache.clear();
 if(!j.HasReferences()||!j.TryConnect())return;
 j.ReleaseReferences();
}
}
