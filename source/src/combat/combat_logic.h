#pragma once
#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <sstream>
namespace Combat {
constexpr double Pi=3.14159265358979323846;
struct Vec3 {double x=0,y=0,z=0;Vec3 operator-(Vec3 b)const{return {x-b.x,y-b.y,z-b.z};}Vec3 operator+(Vec3 b)const{return {x+b.x,y+b.y,z+b.z};}Vec3 operator*(double v)const{return {x*v,y*v,z*v};}double Length()const{return std::sqrt(x*x+y*y+z*z);}double Dot(Vec3 b)const{return x*b.x+y*b.y+z*b.z;}};
struct Rotation {double yaw=0,pitch=0;};
inline double Wrap(double value){value=std::fmod(value,360.);if(value>=180)value-=360;if(value< -180)value+=360;return value;}
inline Rotation Direction(Vec3 from,Vec3 to){Vec3 d=to-from;return {Wrap(std::atan2(d.z,d.x)*180/Pi-90),-Wrap(std::atan2(d.y,std::sqrt(d.x*d.x+d.z*d.z))*180/Pi)};}
inline Vec3 Look(Rotation r){double y=r.yaw*Pi/180,p=r.pitch*Pi/180;return {-std::sin(y)*std::cos(p),-std::sin(p),std::cos(y)*std::cos(p)};}
inline double Angle(Rotation a,Rotation b){return std::hypot(Wrap(a.yaw-b.yaw),Wrap(a.pitch-b.pitch));}
inline double Interpolate(double from,double to,double strength,int mode,double frameDelta){
 double t=strength;
 if(mode==1){t=std::clamp(t,0.,1.);t=t*t*(3-2*t);}
 else if(mode==2){double x=1-std::pow(1-t*frameDelta,3);t=1+2.70158*std::pow(x-1,3)+1.70158*std::pow(x-1,2);}
 return from+Wrap(to-from)*t;
}
inline Vec3 ClosestPointOnBox(Vec3 eye,Vec3 lo,Vec3 hi,double padding=0.05){
 Vec3 pLo{std::min(lo.x+padding,(lo.x+hi.x)*0.5),std::min(lo.y+padding,(lo.y+hi.y)*0.5),std::min(lo.z+padding,(lo.z+hi.z)*0.5)};
 Vec3 pHi{std::max(hi.x-padding,(lo.x+hi.x)*0.5),std::max(hi.y-padding,(lo.y+hi.y)*0.5),std::max(hi.z-padding,(lo.z+hi.z)*0.5)};
 return {std::clamp(eye.x,pLo.x,pHi.x),std::clamp(eye.y,pLo.y,pHi.y),std::clamp(eye.z,pLo.z,pHi.z)};
}
inline double GcdStep(double sensitivity){
 double d1=std::clamp(sensitivity,0.01,1.0)*0.6+0.2;
 return d1*d1*d1*8.0*0.15;
}
inline bool RayBox(Vec3 origin,Vec3 direction,Vec3 lo,Vec3 hi,double maximum,double* hitDistance=nullptr){
 double entry=0,exit=maximum;
 for(int axis=0;axis<3;++axis){double o=axis==0?origin.x:(axis==1?origin.y:origin.z),d=axis==0?direction.x:(axis==1?direction.y:direction.z),a=axis==0?lo.x:(axis==1?lo.y:lo.z),b=axis==0?hi.x:(axis==1?hi.y:hi.z);
  if(std::abs(d)<1e-10){if(o<a||o>b)return false;continue;}
  double first=(a-o)/d,last=(b-o)/d;if(first>last)std::swap(first,last);entry=std::max(entry,first);exit=std::min(exit,last);if(entry>exit)return false;
 }if(hitDistance)*hitDistance=entry;return true;
}
class Random {
 std::mt19937 generator{std::random_device{}()};
public:
 float Real(float low,float high){return high>low?std::uniform_real_distribution<float>(low,high)(generator):low;}
 int Integer(int low,int highExclusive){return highExclusive>low?std::uniform_int_distribution<int>(low,highExclusive-1)(generator):low;}
 bool Chance(int percent){return Integer(1,101)<=std::clamp(percent,0,100);}
};

struct VirtualMouse {unsigned long long releaseAt=0,clicks=0;bool left=false;void Click(unsigned long long now){left=true;releaseAt=now+35;++clicks;}void Update(unsigned long long now){if(now>=releaseAt)left=false;}void Reset(){releaseAt=clicks=0;left=false;}};
}
