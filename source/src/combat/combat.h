#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "client.h"
 namespace Combat {
 void Bind(Client::App& app);
 void Frame(bool allowActions,HWND gameWindow);
 void MouseMoved();
 bool BlocksInventoryClick();
 bool IsScreenOpen();
 bool Shutdown();
}
