#include "combat.h"
#include "combat_logic.h"
#include "jvm_bridge.h"
#include <limits>
#include <mutex>
#include <vector>
namespace Combat {
namespace {
Jvm j;
Random random;
VirtualMouse virtualMouse;
unsigned long long lastMouseMove=0,lastAttack=0,speedReset=0,shieldUntil=0,retryAfter=0;
float pitchSpeed=0,yawSpeed=0;
int lastTick=-1,inventoryStart=-1,closeStart=-1,swordWait=0,axeWait=0,maceWait=0;
unsigned long long nextUseAt=0,nextJumpAt=0,nextIceAt=0;
int noSlowTicks=0;
bool ownSprint=false;
jobject lastWorld=nullptr,lockedTarget=nullptr,ownedInventory=nullptr;
enum class PearlPhase { Idle, RotateDown, Throw, Return };
struct ThrowState { PearlPhase phase=PearlPhase::Idle; int previous=-1,slot=-1,due=0; bool restorePitch=false; float origPitch=0.f,curPitch=0.f; };
ThrowState pearlState,windsState;
bool iceRestorePitch=false,icePlacedInAir=false;
float iceOrigPitch=0.f;
int icePrevSlot=-1;
bool ownShield=false,previousAttack=false,lockModeWas=false,worldReady=false;
std::string bridgeError;
template<class T>T& Value(Client::Module& m,const char* id){return std::get<T>(m.Get(id).value);}
bool B(Client::Module& m,const char* id){return Value<bool>(m,id);}
float N(Client::Module& m,const char* id){return Value<float>(m,id);}
int Mode(Client::Module& m,const char* id){return Value<Client::Choice>(m,id).selected;}
float Sample(Client::Module& m,const char* id){auto range=Value<Client::Range>(m,id);return random.Real(range.minimum,range.maximum);}
int SampleInt(Client::Module& m,const char* id){auto range=Value<Client::Range>(m,id);return random.Integer((int)range.minimum,(int)range.maximum);}
void Replace(jobject& reference,jobject object){if(reference)j.e->DeleteGlobalRef(reference);reference=object?j.e->NewGlobalRef(object):nullptr;j.Check();}
Vec3 Vector(jobject object){return {j.DField(object,"field_1352"),j.DField(object,"field_1351"),j.DField(object,"field_1350")};}
Vec3 Position(jobject entity){return {j.Double(entity,"method_23317"),j.Double(entity,"method_23318"),j.Double(entity,"method_23321")};}
Rotation Angles(jobject entity){return {j.Float(entity,"method_36454"),j.Float(entity,"method_36455")};}
struct Game {
 jobject mc=nullptr,player=nullptr,world=nullptr,screen=nullptr,manager=nullptr,hit=nullptr,hitResult=nullptr,inventory=nullptr;
 jobject mainStack=nullptr,offStack=nullptr,totem=nullptr,shield=nullptr,attackKey=nullptr,useKey=nullptr,sprintKey=nullptr;
 int tick=0;bool left=false,right=false,attackPressed=false;
 float progress=1,frameDelta=1;
 double sensitivity=0.5;
 bool Open(){
  mc=j.Minecraft();if(!mc)return false;
  if(!j.Bool(mc,"method_18854"))throw std::runtime_error("Gameplay requires Minecraft's client thread");
  player=j.Object(mc,"field_1724");world=j.Object(mc,"field_1687");if(!player||!world)return false;
  manager=j.Object(mc,"field_1761");if(!manager)return false;
  screen=j.Object(mc,"field_1755");auto crosshair=j.Object(mc,"field_1765");
  if(j.Is(crosshair,"net/minecraft/class_3966")){hitResult=crosshair;hit=j.Call(crosshair,"method_17782");}
  inventory=j.Call(player,"method_31548");mainStack=j.Call(player,"method_6047");offStack=j.Call(player,"method_6079");
  totem=j.Static("field_8288");shield=j.Static("field_8255");tick=j.IField(player,"field_6012");
  auto counter=j.Call(mc,"method_61966");if(counter){progress=j.Float(counter,"method_60637",JNI_TRUE);frameDelta=j.Float(counter,"method_60636");}
  auto options=j.Object(mc,"field_1690");if(options){
   attackKey=j.Object(options,"field_1886");useKey=j.Object(options,"field_1904");sprintKey=j.Object(options,"field_1867");
   if(attackKey)attackPressed=j.Bool(attackKey,"method_1434");
  }
  return true;
 }
 bool IsTotem(jobject stack){return stack&&j.Same(j.Call(stack,"method_7909"),totem);}
 bool IsShield(jobject stack){return stack&&j.Same(j.Call(stack,"method_7909"),shield);}
 jobject Stack(int index){return j.Call(inventory,"method_5438",index);}
 bool Sword(){return j.Bool(mainStack,"method_31573",j.Static("field_42611"));}
 bool Axe(){return j.Bool(mainStack,"method_31573",j.Static("field_42612"));}
 bool Mace(){return mainStack&&!j.Bool(mainStack,"method_7960")&&j.Same(j.Call(mainStack,"method_7909"),j.Static("field_49814"));}
 bool Weapon(){return Sword()||Axe()||Mace();}
 bool InventoryOpen(){return j.Is(screen,"net/minecraft/class_490");}
 bool OwnInventory(){return ownedInventory&&j.Same(screen,ownedInventory);}
 void ClickSlot(int source,int destination){
  auto handler=j.Object(player,"field_7512");int sync=j.IField(handler,"field_7763");
  j.Void(manager,"method_2906",sync,source,destination,j.Static("field_7791"),player);
 }
};
std::string CleanPlayerName(std::string s){
 std::string out;out.reserve(s.size());
 for(size_t i=0;i<s.size();++i){
  unsigned char c=(unsigned char)s[i];
  if(c==0xC2&&i+1<s.size()&&(unsigned char)s[i+1]==0xA7){i+=2;continue;}
  out.push_back((char)c);
 }
 while(!out.empty()&&(unsigned char)out.front()<=' ')out.erase(out.begin());
 while(!out.empty()&&(unsigned char)out.back()<=' ')out.pop_back();
 return out;
}
bool Friendly(Client::Module& module,jobject player){
 if(!B(module,"respectFriends")||!j.Is(player,"net/minecraft/class_1657"))return false;
 std::string name=CleanPlayerName(j.Name(player));
 if(Client::State().IsFriend(name))return true;

 size_t i=0;
 while(i<name.size()){
  while(i<name.size()&&(unsigned char)name[i]<=' ')++i;
  size_t start=i;
  while(i<name.size()&&(unsigned char)name[i]>' ')++i;
  if(i>start&&Client::State().IsFriend(name.substr(start,i-start)))return true;
 }
 return false;
}
void QueueKeyPress(jobject key){if(key&&j.IField(key,"field_1661")==0)j.SetIField(key,"field_1661",1);}
void StopShield(Game& game,bool immediate=false){if(ownShield){if(game.useKey)j.SetBField(game.useKey,"field_1653",false);if((immediate||!game.useKey)&&game.player&&game.manager)j.Void(game.manager,"method_2897",game.player);ownShield=false;shieldUntil=0;}}
void CloseOwned(Game& game){if(ownedInventory){if(game.OwnInventory())j.Void(game.mc,"method_1507",(jobject)nullptr);Replace(ownedInventory,nullptr);}inventoryStart=closeStart=-1;}
void ResetThrow(ThrowState& st){st.phase=PearlPhase::Idle;st.previous=st.slot=-1;st.due=0;st.restorePitch=false;st.curPitch=0.f;}
void ResetPearl(){ResetThrow(pearlState);ResetThrow(windsState);}

void SelectSlot(Game& game,int slot){j.Void(game.inventory,"method_61496",slot);}
void CancelThrow(Game& game,ThrowState& st,bool restore=true){
 if(st.restorePitch&&game.player)j.Void(game.player,"method_36457",(jfloat)st.origPitch);
 if(restore&&st.phase!=PearlPhase::Idle&&st.previous>=0&&j.Int(game.inventory,"method_67532")==st.slot)SelectSlot(game,st.previous);
 ResetThrow(st);
}
void CancelPearl(Game& game,bool restore=true){CancelThrow(game,pearlState,restore);}
void Cleanup(const std::string& id){
 try {j.Connect();LocalFrame locals(j);Game game;bool hasWorld=game.Open();
  if(id=="key_pearl"){if(hasWorld)CancelThrow(game,pearlState,B(Client::State().Get(id),"switchBack"));else ResetThrow(pearlState);Client::State().Get(id).actionRequested=false;}
  if(id=="key_winds"){if(hasWorld)CancelThrow(game,windsState,B(Client::State().Get(id),"switchBack"));else ResetThrow(windsState);Client::State().Get(id).actionRequested=false;}
  if(id=="inventory_totem") {if(hasWorld)CloseOwned(game);else Replace(ownedInventory,nullptr);}
  if(id=="trigger_bot"){if(hasWorld)StopShield(game,true);ownShield=false;virtualMouse.Reset();}
  if(id=="auto_sprint"){if(hasWorld&&ownSprint&&game.sprintKey)j.SetBField(game.sprintKey,"field_1653",false);ownSprint=false;}
  if(id=="no_slow"){noSlowTicks=0;}
  if(id=="ice_speed"){if(hasWorld&&iceRestorePitch&&game.player)j.Void(game.player,"method_36457",(jfloat)iceOrigPitch);if(hasWorld&&icePrevSlot>=0)SelectSlot(game,icePrevSlot);iceRestorePitch=false;icePlacedInAir=false;icePrevSlot=-1;}
 }catch(...){ownShield=false;ownSprint=false;noSlowTicks=0;iceRestorePitch=false;icePlacedInAir=false;icePrevSlot=-1;virtualMouse.Reset();ResetPearl();}
}
void ResetWorld(Game& game){
 if(lastWorld&&j.Same(lastWorld,game.world))return;
 Replace(lastWorld,game.world);Replace(lockedTarget,nullptr);Replace(ownedInventory,nullptr);
 ResetPearl();lastAttack=0;lastTick=-1;inventoryStart=closeStart=-1;previousAttack=false;ownShield=false;shieldUntil=0;
}

void Trigger(Game& game,Client::Module& module,unsigned long long now){
 virtualMouse.Update(now);
 if(ownShield&&now>=shieldUntil)StopShield(game);
 module.status="Ready | virtual clicks: "+std::to_string(virtualMouse.clicks);
 if(game.screen&&!B(module,"inScreen"))return;
 if(B(module,"onLeftClick")&&!game.left)return;
 if(!B(module,"whileUse")&&!ownShield&&j.Bool(game.player,"method_6115"))return;
 bool ground=j.Bool(game.player,"method_24828");double fall=j.DField(game.player,"field_6017");
 auto velocity=j.Call(game.player,"method_18798");double vy=velocity?j.DField(velocity,"field_1351"):0.0;
 if(!B(module,"whileAscend")&&!ground&&(vy>0||fall<=0))return;
 if(B(module,"smartCrit")&&!ground&&vy>=-0.02)return;
 bool axe=game.Axe(),sword=game.Sword(),mace=game.Mace();if(!B(module,"allItems")&&!axe&&!sword&&!mace)return;
 jobject target=game.hit;if(!target||j.Same(target,game.player)||!j.Bool(target,"method_5805"))return;
 if(!j.Is(target,"net/minecraft/class_1657")&&!(B(module,"strayBypass")&&j.Is(target,"net/minecraft/class_1642"))&&!B(module,"allEntities"))return;
 if(Friendly(module,target))return;
 if(B(module,"checkShield")&&j.Is(target,"net/minecraft/class_1657")&&j.Bool(target,"method_6039")){
  Vec3 direction=Position(game.player)-Position(target);if(Look(Angles(target)).Dot(direction)>=0)return;
 }
 bool axeTiming=axe&&!B(module,"allItems");
 bool maceTiming=mace&&!B(module,"allItems");
 const char* critKey=maceTiming?"onlyCritMace":(axeTiming?"onlyCritAxe":"onlyCritSword");
 if(B(module,critKey)&&(ground||fall<=0||vy>=-0.02))return;

 if(swordWait<0)swordWait=0;if(axeWait<0)axeWait=0;if(maceWait<0)maceWait=0;
 int activeWait=maceTiming?maceWait:(axeTiming?axeWait:swordWait);
 if(lastAttack&&now-lastAttack<(unsigned long long)activeWait){
  if(B(module,"useShield")&&game.IsShield(game.offStack)&&!game.right&&!ownShield&&game.useKey){
   j.SetBField(game.useKey,"field_1653",true);ownShield=true;shieldUntil=now+(int)N(module,"shieldTime");
  }return;
 }

 if(j.Bool(game.player,"method_3144")){module.status="Paused: hands busy";return;}
 if(j.Bool(game.player,"method_75202",game.mainStack,0)){module.status="Waiting for attack charge";return;}

 jobject piercing=j.Call(game.mainStack,"method_58694",j.Static("field_63631"));
 if(piercing&&j.Bool(game.manager,"method_2928"))piercing=nullptr;
 if(!piercing){
  jobject range=j.Call(game.mainStack,"method_58694",j.Static("field_64680"));
  if(range&&!j.Bool(range,"method_76736",game.player,j.Call(game.hitResult,"method_17784"))){module.status="Target out of attack range";return;}
  if(game.hitResult){
   Vec3 eye=Vector(j.Call(game.player,"method_5836",game.progress));
   Vec3 hitPos=Vector(j.Call(game.hitResult,"method_17784"));
   if((hitPos-eye).Length()>N(module,"maxReach")){module.status="Target out of reach";return;}
  }
 }
 if(j.IField(game.mc,"field_1771")>0){module.status="Attack cooldown";return;}
 StopShield(game);
 if(game.screen)return;

 if(game.attackKey){
  QueueKeyPress(game.attackKey);
 }else if(piercing){
  j.Void(game.manager,"method_75407",piercing);
  j.Void(game.player,"method_6104",j.Static("field_5808"));
 }else{
  j.Void(game.manager,"method_2918",game.player,target);
  if(B(module,"swing"))j.Void(game.player,"method_6104",j.Static("field_5808"));
 }
 module.status=piercing?"Pierced target":"Attacked target";
 if(B(module,"clickSimulation"))virtualMouse.Click(now);
 module.status+=" | virtual clicks: "+std::to_string(virtualMouse.clicks);
 if(maceTiming)maceWait=SampleInt(module,"maceDelay");else if(axeTiming)axeWait=SampleInt(module,"axeDelay");else swordWait=SampleInt(module,"swordDelay");lastAttack=now;
}
std::vector<jobject> Players(Game& game){
 auto list=j.Call(game.world,"method_18456");

 static jmethodID size=nullptr,get=nullptr;
 if(!size){jclass listType=j.Class("java/util/List");size=j.e->GetMethodID(listType,"size","()I");get=j.e->GetMethodID(listType,"get","(I)Ljava/lang/Object;");j.Check();}
 int count=j.e->CallIntMethod(list,size);j.Check();std::vector<jobject> result;
 for(int i=0;i<std::min(count,512);++i){auto player=j.e->CallObjectMethod(list,get,i);j.Check();if(player&&!j.Same(player,game.player))result.push_back(player);}return result;
}
bool UnderCrosshair(Game& game,jobject target,double radius){
 if(game.hit)return j.Same(game.hit,target);
 auto box=j.Call(target,"method_5829");Vec3 lo{j.DField(box,"field_1323"),j.DField(box,"field_1322"),j.DField(box,"field_1321")},hi{j.DField(box,"field_1320"),j.DField(box,"field_1325"),j.DField(box,"field_1324")};
 Vec3 eye=Vector(j.Call(game.player,"method_5836",game.progress));
 double targetDistance=0;
 if(!RayBox(eye,Look(Angles(game.player)),lo,hi,radius,&targetDistance))return false;
 auto block=j.Call(game.player,"method_5745",radius,game.progress,JNI_FALSE);
 if(block){Vec3 position=Vector(j.Call(block,"method_17784"));if((position-eye).Length()+1e-5<targetDistance)return false;}
 return true;
}
void SendPacket(jobject network,jobject packet){
 if(network&&packet)j.Void(network,"method_52787",packet);
}

void ThrowHotbarItem(Game& game,Client::Module& module,bool requested,ThrowState& st,const char* itemField,const char* itemLabel,bool silentDown){
 module.status="Ready";
 if(game.screen){CancelThrow(game,st,B(module,"switchBack"));module.status="Paused: screen open";return;}
 if(st.phase!=PearlPhase::Idle&&j.Int(game.inventory,"method_67532")!=st.slot){ResetThrow(st);module.status="Cancelled: slot changed";return;}
 auto item=j.Static(itemField);auto cooldown=j.Call(game.player,"method_7357");
 auto matches=[&](jobject stack){return stack&&!j.Bool(stack,"method_7960")&&j.Same(j.Call(stack,"method_7909"),item);};
 if(st.phase==PearlPhase::Idle){
  if(!requested)return;
  int found=-1;for(int slot=0;slot<9;++slot)if(matches(game.Stack(slot))){found=slot;break;}
  if(found<0){module.status=std::string("No ")+itemLabel+" in hotbar";return;}
  if(j.Bool(cooldown,"method_7904",game.Stack(found))){module.status=std::string(itemLabel)+" on cooldown";return;}
  if(j.Bool(game.player,"method_6115")){module.status="Busy using an item";return;}
  st.previous=j.Int(game.inventory,"method_67532");st.slot=found;
  StopShield(game);SelectSlot(game,st.slot);
  if(silentDown){
   st.origPitch=(float)Angles(game.player).pitch;
   st.curPitch=st.origPitch;
   st.restorePitch=true;
   st.phase=PearlPhase::RotateDown;
  }else{
   st.phase=PearlPhase::Throw;
   st.due=game.tick+(int)N(module,"delay");
  }
 }
 if(st.phase==PearlPhase::RotateDown){
  double target=N(module,"downPitch");
  double gcd=GcdStep(0.5);
  double diff=target-st.curPitch;
  double maxStep=(double)N(module,"rotSpeed")*std::clamp((double)game.frameDelta,0.05,1.0);
  double step=std::clamp(diff,-maxStep,maxStep);
  double q=std::round(step/gcd)*gcd;
  if(std::abs(q)<gcd&&std::abs(diff)>=gcd)q=(diff>0?gcd:-gcd);
  st.curPitch=(float)std::clamp(st.curPitch+q,-90.,90.);
  j.Void(game.player,"method_36457",(jfloat)st.curPitch);
  module.status="Rotating down";
  if(std::abs(target-st.curPitch)<=5.0){
   st.phase=PearlPhase::Throw;
   st.due=game.tick+(int)N(module,"delay");
  }else return;
 }
 if(st.phase==PearlPhase::Throw){
  module.status="Waiting to throw";if(game.tick<st.due)return;
  auto stack=game.Stack(st.slot);
  if(!matches(stack)||j.Bool(cooldown,"method_7904",stack)||j.Bool(game.player,"method_6115")){CancelThrow(game,st,B(module,"switchBack"));module.status="Throw cancelled";return;}
  if(game.useKey){
   QueueKeyPress(game.useKey);
  }else{
   auto result=j.Call(game.manager,"method_2919",game.player,j.Static("field_5808"));
   if(result&&j.Bool(result,"method_23665"))j.Void(game.player,"method_6104",j.Static("field_5808"));
  }
  int retDelay=std::max(silentDown?1:0,(int)N(module,"switchDelay"));
  st.phase=PearlPhase::Return;st.due=game.tick+retDelay;
  if(!B(module,"switchBack")&&!silentDown){ResetThrow(st);module.status=std::string(itemLabel)+" used";return;}
 }
 if(st.phase==PearlPhase::Return){
  module.status="Returning rotation";
  if(game.tick<st.due)return;
  if(st.restorePitch){
   double diff=st.origPitch-st.curPitch;
   double gcd=GcdStep(0.5);
   double maxStep=(double)N(module,"rotSpeed")*std::clamp((double)game.frameDelta,0.05,1.0);
   double step=std::clamp(diff,-maxStep,maxStep);
   double q=std::round(step/gcd)*gcd;
   if(std::abs(q)<gcd&&std::abs(diff)>=gcd)q=(diff>0?gcd:-gcd);
   st.curPitch=(float)std::clamp(st.curPitch+q,-90.,90.);
   j.Void(game.player,"method_36457",(jfloat)st.curPitch);
   if(std::abs(st.origPitch-st.curPitch)>5.0)return;
   j.Void(game.player,"method_36457",(jfloat)st.origPitch);
   st.restorePitch=false;
  }
  CancelThrow(game,st,B(module,"switchBack"));module.status=std::string(itemLabel)+" used; slot restored";
 }
}

void IceSpeed(Game& game,Client::Module& module,unsigned long long now){
 if(game.screen){
  if(iceRestorePitch){j.Void(game.player,"method_36457",(jfloat)iceOrigPitch);iceRestorePitch=false;}
  if(icePrevSlot>=0&&B(module,"switchBack")){SelectSlot(game,icePrevSlot);icePrevSlot=-1;}
  module.status="Paused: screen open";return;
 }
 if(iceRestorePitch){
  j.Void(game.player,"method_36457",(jfloat)iceOrigPitch);
  iceRestorePitch=false;
 }
 if(icePrevSlot>=0&&B(module,"switchBack")){
  SelectSlot(game,icePrevSlot);
  icePrevSlot=-1;
 }
 bool onGround=j.Bool(game.player,"method_24828");
 if(onGround){
  icePlacedInAir=false;
  module.status="Ready (grounded)";
  return;
 }
 if(icePlacedInAir){module.status="Placed for this jump";return;}
 auto vel=j.Call(game.player,"method_18798");
 double vy=vel?j.DField(vel,"field_1351"):0.0;
 if(vy>=-0.04){module.status="Waiting fall";return;}
 bool w=(GetAsyncKeyState('W')&0x8000)!=0,s=(GetAsyncKeyState('S')&0x8000)!=0;
 bool a=(GetAsyncKeyState('A')&0x8000)!=0,d=(GetAsyncKeyState('D')&0x8000)!=0;
 if(B(module,"onlyMoving")&&!(w||s||a||d)){module.status="Idle";return;}
 if(now<nextIceAt){module.status="Waiting delay";return;}
 auto isIce=[&](jobject stack){
  if(!stack||j.Bool(stack,"method_7960"))return false;
  jobject item=j.Call(stack,"method_7909");if(!item)return false;
  jclass itemCls=j.Class("net/minecraft/class_1792");
  static jmethodID toStr=nullptr;
  if(!toStr){toStr=j.e->GetMethodID(itemCls,"method_7876","()Ljava/lang/String;");j.Check();}
  jstring js=(jstring)j.e->CallObjectMethod(item,toStr);j.Check();
  std::string key;
  if(js){const char* utf=j.e->GetStringUTFChars(js,nullptr);if(utf){key=utf;j.e->ReleaseStringUTFChars(js,utf);}j.e->DeleteLocalRef(js);}
  return key=="block.minecraft.ice"||key=="block.minecraft.packed_ice"||key=="block.minecraft.blue_ice"||
         key=="item.minecraft.ice"||key=="item.minecraft.packed_ice"||key=="item.minecraft.blue_ice";
 };
 int curSlot=j.Int(game.inventory,"method_67532");
 int iceSlot=isIce(game.Stack(curSlot))?curSlot:-1;
 if(iceSlot<0&&B(module,"autoSwitch")){
  for(int slot=0;slot<9;++slot)if(isIce(game.Stack(slot))){iceSlot=slot;break;}
 }
 if(iceSlot<0){module.status="No ice in hotbar";return;}
 if(iceSlot!=curSlot){icePrevSlot=curSlot;SelectSlot(game,iceSlot);}
 Rotation orig=Angles(game.player);
 double gcd=GcdStep(0.5);
 float targetPitch=(float)std::clamp(orig.pitch+std::round((N(module,"pitch")-orig.pitch)/gcd)*gcd,-90.,90.);
 if(B(module,"silent")){
  iceOrigPitch=(float)orig.pitch;
  iceRestorePitch=true;
  j.Void(game.player,"method_36457",(jfloat)targetPitch);
  if(game.useKey)QueueKeyPress(game.useKey);
  icePlacedInAir=true;
  nextIceAt=now+(unsigned long long)N(module,"delay");
  module.status="Placed ice";
 }else{
  double diff=targetPitch-orig.pitch;
  double step=std::clamp(diff,-45.0,45.0);
  double q=std::round(step/gcd)*gcd;
  j.Void(game.player,"method_36457",(jfloat)std::clamp(orig.pitch+q,-90.,90.));
  if(std::abs(diff)<=8.0&&game.useKey){
   QueueKeyPress(game.useKey);
   icePlacedInAir=true;
   nextIceAt=now+(unsigned long long)N(module,"delay");
   module.status="Placed ice";
  }else{
   module.status="Rotating";
  }
 }
}

void AutoSprint(Game& game,Client::Module& module){
 if(game.screen||!game.sprintKey){
  if(ownSprint&&game.sprintKey){j.SetBField(game.sprintKey,"field_1653",false);ownSprint=false;}
  module.status=game.screen?"Paused: screen open":"Ready";
  return;
 }
 bool forward=(GetAsyncKeyState('W')&0x8000)!=0;
 if(forward){
  j.SetBField(game.sprintKey,"field_1653",true);
  ownSprint=true;
  if(!j.Bool(game.player,"method_6115"))j.Void(game.player,"method_5728",JNI_TRUE);
  module.status="Sprinting";
 }else{
  if(ownSprint){j.SetBField(game.sprintKey,"field_1653",false);ownSprint=false;}
  module.status="Ready";
 }
}

void NoDelay(Game& game,Client::Module& module,unsigned long long now){
 if(game.screen){module.status="Paused: screen open";return;}
 int lo=(int)std::min(N(module,"minDelay"),N(module,"maxDelay"));
 int hi=(int)std::max(N(module,"minDelay"),N(module,"maxDelay"));
 if(B(module,"jump")){
  if(now>=nextJumpAt&&j.IField(game.player,"field_6228")>0){
   j.SetIField(game.player,"field_6228",0);
   nextJumpAt=now+random.Integer(lo,hi);
  }
 }
 if(B(module,"use")&&game.useKey&&j.Bool(game.useKey,"method_1434")){
  if(now>=nextUseAt&&j.IField(game.mc,"field_1752")>0){
   j.SetIField(game.mc,"field_1752",0);
   nextUseAt=now+random.Integer(lo,hi);
  }
 }
 module.status="Active";
}

bool NoSlowItemAllowed(Game& game,Client::Module& module,bool& isOff){
 jobject activeHand=j.Call(game.player,"method_6058");
 jobject offHand=j.Static("field_5810");
 isOff=activeHand&&j.Same(activeHand,offHand);
 jobject useStack=isOff?game.offStack:game.mainStack;
 bool isShield=game.IsShield(useStack);
 std::string key;
 if(useStack&&!j.Bool(useStack,"method_7960")){
  jobject item=j.Call(useStack,"method_7909");
  if(item){
   jclass itemCls=j.Class("net/minecraft/class_1792");
   static jmethodID toStr=nullptr;
   if(!toStr){toStr=j.e->GetMethodID(itemCls,"method_7876","()Ljava/lang/String;");j.Check();}
   jstring js=(jstring)j.e->CallObjectMethod(item,toStr);j.Check();
   if(js){const char* utf=j.e->GetStringUTFChars(js,nullptr);if(utf){key=utf;j.e->ReleaseStringUTFChars(js,utf);}j.e->DeleteLocalRef(js);}
  }
 }
 bool isBow=(key.find("bow")!=std::string::npos||key.find("trident")!=std::string::npos);
 if(isShield)return B(module,"shield");
 if(isBow)return B(module,"bow");
 return B(module,"food");
}

void NoSlowSpeed(Game& game,Client::Module& module){
 if(game.screen||!j.Bool(game.player,"method_6115")){module.status="Ready";return;}
 bool isOff=false;
 if(!NoSlowItemAllowed(game,module,isOff)){module.status="Filtered item";return;}
 bool w=(GetAsyncKeyState('W')&0x8000)!=0,s=(GetAsyncKeyState('S')&0x8000)!=0;
 bool a=(GetAsyncKeyState('A')&0x8000)!=0,d=(GetAsyncKeyState('D')&0x8000)!=0;
 if(w&&!s)j.Void(game.player,"method_5728",JNI_TRUE);
 if(w||s||a||d){
  double yawRad=Angles(game.player).yaw*Pi/180.0;
  double fwd=(w?1.0:0.0)-(s?1.0:0.0);
  double strafe=(a?1.0:0.0)-(d?1.0:0.0);
  double len=std::hypot(fwd,strafe);
  if(len>0.0){
   fwd/=len;strafe/=len;
   bool onGround=j.Bool(game.player,"method_24828");
   double targetSpeed=onGround?(w&&!s?0.2806:0.2158):0.25;
   auto vel=j.Call(game.player,"method_18798");
   double curVx=vel?j.DField(vel,"field_1352"):0.0;
   double curVy=vel?j.DField(vel,"field_1351"):0.0;
   double curVz=vel?j.DField(vel,"field_1350"):0.0;
   if(std::hypot(curVx,curVz)<targetSpeed*0.95){
    double vx=(-std::sin(yawRad)*fwd+std::cos(yawRad)*strafe)*targetSpeed;
    double vz=(std::cos(yawRad)*fwd+std::sin(yawRad)*strafe)*targetSpeed;
    j.Void(game.player,"method_18800",vx,curVy,vz);
   }
  }
 }
 module.status="Active";
}

void NoSlowPacket(Game& game,Client::Module& module){
 if(game.screen||!j.Bool(game.player,"method_6115")){noSlowTicks=0;return;}
 bool isOff=false;
 if(!NoSlowItemAllowed(game,module,isOff)){noSlowTicks=0;return;}
 ++noSlowTicks;
 int mode=Mode(module,"mode");
 if(mode==2)return;
 jobject net=nullptr;
 try{net=j.Call(game.mc,"method_1562");}catch(...){net=nullptr;}
 if(!net)return;
 if(mode==0){

  if(noSlowTicks>=2&&(noSlowTicks%3==2)){
   jclass pktCls=j.Class("net/minecraft/class_2886");
   static jmethodID ctor=nullptr;
   if(!ctor){ctor=j.e->GetMethodID(pktCls,"<init>","(Lnet/minecraft/class_1268;IFF)V");j.Check();}
   Rotation rot=Angles(game.player);
   jobject swapHand=isOff?j.Static("field_5808"):j.Static("field_5810");
   jobject pkt=j.e->NewObject(pktCls,ctor,swapHand,(jint)0,(jfloat)rot.yaw,(jfloat)rot.pitch);j.Check();
   SendPacket(net,pkt);
  }
 }else if(mode==1){

  if(!isOff&&(noSlowTicks%2==1)){
   int cur=j.Int(game.inventory,"method_67532");
   jclass slotCls=j.Class("net/minecraft/class_2868");
   static jmethodID sctor=nullptr;
   if(!sctor){sctor=j.e->GetMethodID(slotCls,"<init>","(I)V");j.Check();}
   SendPacket(net,j.e->NewObject(slotCls,sctor,(jint)((cur+1)%9)));
   SendPacket(net,j.e->NewObject(slotCls,sctor,(jint)cur));
  }
 }
}
void Inventory(Game& game,Client::Module& module){
 module.status="Ready";
 if(ownedInventory&&!game.OwnInventory()){Replace(ownedInventory,nullptr);inventoryStart=closeStart=-1;}
 int preferred=(int)N(module,"totemSlot")-1;bool hotbar=B(module,"hotbar");
 std::vector<int> sources;for(int slot=9;slot<36;++slot)if(game.IsTotem(game.Stack(slot)))sources.push_back(slot);
 bool missingOff=!game.IsTotem(game.offStack),missingHot=hotbar&&!game.IsTotem(game.Stack(preferred));
 if(!game.InventoryOpen()){
  inventoryStart=closeStart=-1;
  if(!game.screen&&B(module,"autoOpen")&&!sources.empty()&&(missingOff||missingHot)){
   auto screen=j.InventoryScreen(game.player);j.Void(game.mc,"method_1507",screen);Replace(ownedInventory,screen);game.screen=screen;
  }else return;
 }
 if(inventoryStart<0)inventoryStart=game.tick;
 if(B(module,"autoSwitch"))j.Void(game.inventory,"method_61496",preferred);
 if(game.tick-inventoryStart<std::max(0,(int)N(module,"delay")-1))return;
 if(!sources.empty()){
  int source=sources[Mode(module,"mode")==0?0:random.Integer(0,(int)sources.size())];
  if(missingOff){game.ClickSlot(source,40);module.status="Equipped offhand totem";return;}
  if(missingHot&&(j.Bool(game.Stack(preferred),"method_7960")||B(module,"forceTotem"))){game.ClickSlot(source,preferred);module.status="Equipped hotbar totem";return;}
 }
 if(game.OwnInventory()){

  bool blockedHot=hotbar&&missingHot&&!j.Bool(game.Stack(preferred),"method_7960")&&!B(module,"forceTotem");
  bool finished=!missingOff&&(!missingHot||blockedHot);
  if(finished||sources.empty()){
   if(closeStart<0)closeStart=game.tick;
   if(game.tick-closeStart>=(int)N(module,"stayOpenFor"))CloseOwned(game);
  }else closeStart=-1;
 }
}
}
void MouseMoved(){lastMouseMove=GetTickCount64();}
bool Shutdown(){
 worldReady=false;ResetPearl();
 if(!lastWorld&&!lockedTarget&&!ownedInventory&&!j.HasReferences()){observedVM.store(nullptr);return true;}
 try {
  j.Connect();
  Replace(lastWorld,nullptr);Replace(lockedTarget,nullptr);Replace(ownedInventory,nullptr);
  j.ReleaseReferences();observedVM.store(nullptr);ownShield=false;virtualMouse.Reset();return true;
 }catch(...){return false;}
}
bool BlocksInventoryClick(){return worldReady&&ownedInventory!=nullptr&&Client::State().Get("inventory_totem").running;}
bool IsScreenOpen(){
 if(!j.TryConnect())return false;
 try{
  LocalFrame locals(j);
  jobject mc=j.Minecraft();if(!mc||!j.Bool(mc,"method_18854"))return false;
  jobject screen=j.Object(mc,"field_1755");
  return screen&&j.Is(screen,"net/minecraft/class_465");
 }catch(...){return false;}
}
 void Bind(Client::App& app){
 for(const char* id:{"trigger_bot","inventory_totem","key_pearl","key_winds","auto_sprint","no_delay","no_slow","ice_speed"}){
  auto& module=app.Get(id);std::string name=id;
  module.onStart=[name]{auto& m=Client::State().Get(name);m.status="Connecting to Minecraft";retryAfter=0;
   if(name=="trigger_bot"){lastAttack=0;swordWait=SampleInt(m,"swordDelay");axeWait=SampleInt(m,"axeDelay");maceWait=SampleInt(m,"maceDelay");virtualMouse.Reset();}
   if(name=="inventory_totem")inventoryStart=closeStart=-1;
   if(name=="key_pearl"){ResetThrow(pearlState);m.actionRequested=false;}
   if(name=="key_winds"){ResetThrow(windsState);m.actionRequested=false;}
   if(name=="no_delay"){nextUseAt=nextJumpAt=0;}
   if(name=="no_slow"){noSlowTicks=0;}
   if(name=="ice_speed"){nextIceAt=0;icePlacedInAir=false;}
  };
  module.onStop=[name]{Cleanup(name);Client::State().Get(name).status="Disabled";};
 }
}
void Frame(bool allowActions,HWND gameWindow){
 (void)gameWindow;
 auto& app=Client::State();
 auto& pearl=app.Get("key_pearl");bool requested=pearl.actionRequested;pearl.actionRequested=false;
 auto& winds=app.Get("key_winds");bool windsReq=winds.actionRequested;winds.actionRequested=false;
 bool enabled=false;
 static const char* const ids[]={"trigger_bot","inventory_totem","key_pearl","key_winds","auto_sprint","no_delay","no_slow","ice_speed"};
 for(const char* id:ids){auto& m=app.Get(id);enabled|=m.running;if(!m.running)m.status="Disabled";}
 if(!enabled)return;
 unsigned long long now=GetTickCount64();virtualMouse.Update(now);if(now<retryAfter)return;
 try{
  j.Connect();LocalFrame locals(j);Game game;
  if(!game.Open()){ResetPearl();worldReady=false;Replace(lastWorld,nullptr);Replace(lockedTarget,nullptr);Replace(ownedInventory,nullptr);ownShield=false;ownSprint=false;noSlowTicks=0;for(const char* id:ids)if(app.Get(id).running)app.Get(id).status="Waiting for a world/player";return;}
  worldReady=true;
  ResetWorld(game);
  game.left=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;game.right=(GetAsyncKeyState(VK_RBUTTON)&0x8000)!=0;
  if(!allowActions||(gameWindow&&GetForegroundWindow()!=gameWindow)){
   if(pearlState.phase!=PearlPhase::Idle)CancelThrow(game,pearlState,B(pearl,"switchBack"));
   if(windsState.phase!=PearlPhase::Idle)CancelThrow(game,windsState,B(winds,"switchBack"));
   if(ownSprint&&game.sprintKey){j.SetBField(game.sprintKey,"field_1653",false);ownSprint=false;}
   StopShield(game);if(ownedInventory&&!app.Get("inventory_totem").running)CloseOwned(game);
   for(const char* id:ids)if(app.Get(id).running)app.Get(id).status="Paused: menu open or game unfocused";return;
  }
  bool pearlBusy=pearlState.phase!=PearlPhase::Idle||windsState.phase!=PearlPhase::Idle;
  if(pearl.running)ThrowHotbarItem(game,pearl,requested,pearlState,"field_8634","Pearl",false);
  if(winds.running&&pearlState.phase==PearlPhase::Idle)ThrowHotbarItem(game,winds,windsReq,windsState,"field_49098","Wind Charge",B(winds,"silentDown"));
  pearlBusy|=requested||windsReq||pearlState.phase!=PearlPhase::Idle||windsState.phase!=PearlPhase::Idle;
  auto& sprint=app.Get("auto_sprint");if(sprint.running)AutoSprint(game,sprint);
  auto& nodelay=app.Get("no_delay");if(nodelay.running)NoDelay(game,nodelay,now);
  auto& noslow=app.Get("no_slow");if(noslow.running)NoSlowSpeed(game,noslow);
  if(game.tick!=lastTick){lastTick=game.tick;
   if(noslow.running)NoSlowPacket(game,noslow);
   auto& ice=app.Get("ice_speed");if(ice.running&&!pearlBusy)IceSpeed(game,ice,now);
   auto& trigger=app.Get("trigger_bot");if(trigger.running&&!pearlBusy)Trigger(game,trigger,now);
   auto& inventory=app.Get("inventory_totem");if(inventory.running&&!pearlBusy)Inventory(game,inventory);
  }
 }catch(const std::exception& error){
  ResetPearl();worldReady=false;bridgeError=error.what();retryAfter=now+1000;
  for(const char* id:ids)if(app.Get(id).running)app.Get(id).status="Bridge error: "+bridgeError;
 }
}
}
