#pragma once

namespace Menu
{

    void  Init(int default_scale);
    void  Frame();
    void  Shutdown();

    void  SetInGame(bool enabled);
    void  SetScreenOpen(bool open);
    bool  IsVisible();
    void  SetVisible(bool visible);
    void  ToggleHud();
    bool  SafeMode();
    void  SetSafeMode(bool enabled);
    void  SetUnhookHandler(void (*handler)());

    void  ClearColor(float* rgb);
    void  RequiredSize(int scale, float* w, float* h);
    void  DebugOpen(int what);
    void  DebugVisual(int section);
    void  DebugSearch(const char* query=nullptr);
    void  SetWindowPositions(float menu_x, float menu_y);
}
