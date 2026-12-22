#pragma once
#include <cstdint>
#include <windows.h>
#include <gl/GL.h>

struct ScreenTarget {
 using BindFramebuffer=void(APIENTRY*)(GLenum,GLuint);
 using BindBuffer=void(APIENTRY*)(GLenum,GLuint);
 BindFramebuffer bind{};
 BindBuffer bindBuffer{};
 GLint framebuffer=0, drawBuffer=0;
 GLint unpackBuffer=0,unpack[8]{};
 inline static constexpr GLenum unpackNames[8]={0x0CF0,0x0CF1,0x0CF2,0x0CF3,0x0CF4,0x0CF5,0x806E,0x806D};
 GLboolean color[4]{}, discard=GL_FALSE, srgb=GL_FALSE;
 bool valid=false;
 ScreenTarget(){
  bind=reinterpret_cast<BindFramebuffer>(wglGetProcAddress("glBindFramebuffer"));
  if(!bind || reinterpret_cast<uintptr_t>(bind)<=3 || reinterpret_cast<intptr_t>(bind)==-1)return;
  bindBuffer=reinterpret_cast<BindBuffer>(wglGetProcAddress("glBindBuffer"));
  if(!bindBuffer||reinterpret_cast<uintptr_t>(bindBuffer)<=3||reinterpret_cast<intptr_t>(bindBuffer)==-1)return;

  glGetIntegerv(0x88EF,&unpackBuffer);
  for(int i=0;i<8;++i)glGetIntegerv(unpackNames[i],&unpack[i]);
  bindBuffer(0x88EC,0);
  for(int i=0;i<8;++i)glPixelStorei(unpackNames[i],i==5?1:0);
  glGetIntegerv(0x8CA6,&framebuffer);
  glGetBooleanv(GL_COLOR_WRITEMASK,color);
  discard=glIsEnabled(0x8C89);srgb=glIsEnabled(0x8DB9);
  bind(0x8CA9,0);
  glGetIntegerv(GL_DRAW_BUFFER,&drawBuffer);
  glDrawBuffer(GL_BACK);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
  glDisable(0x8C89);glDisable(0x8DB9);
  valid=true;
 }
 ~ScreenTarget(){
  if(!valid)return;
  glDrawBuffer(drawBuffer);bind(0x8CA9,framebuffer);
  glColorMask(color[0],color[1],color[2],color[3]);
  if(discard)glEnable(0x8C89);else glDisable(0x8C89);
  if(srgb)glEnable(0x8DB9);else glDisable(0x8DB9);
  for(int i=0;i<8;++i)glPixelStorei(unpackNames[i],unpack[i]);
  bindBuffer(0x88EC,unpackBuffer);
 }
};
