#pragma once
#include <windows.h>

namespace Overlay {

 bool Prepare(HDC dc, HWND game, bool wanted);

 bool Begin();

 void Present();

 void End();

 void Suspend();

 bool Failed();

 bool IsOwnDc(HDC dc);
 void Shutdown();
}
