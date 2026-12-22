#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <wincodec.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "json.hpp"
#include "launcher_gui.h"
#include "menu_fonts.h"
#include "profile_assets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {
constexpr int kWinW = 580;
constexpr int kWinH = 364;
constexpr float kCornerR = 26.f;
constexpr const char* kVersionText = "Update: 1.0.4";
constexpr const char* kDefaultKey = "eva-84920-94810293847102_918273645019";

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;

ID3D11ShaderResourceView* g_logoTex = nullptr;
ID3D11ShaderResourceView* g_avatarTex = nullptr;
ID3D11ShaderResourceView* g_discordAvatarTex = nullptr;

constexpr const char* kDefaultDiscordClientId = "";

struct DiscordProfile {
    std::mutex mu;
    bool loaded = false;
    bool online = false;
    bool texUploaded = false;
    std::string displayName;
    std::vector<uint8_t> avatarRgba;
    UINT avatarW = 0;
    UINT avatarH = 0;
};

std::string ResolveDiscordClientId() {
    char envBuf[64]{};
    DWORD n = GetEnvironmentVariableA("MCUI_DISCORD_CLIENT_ID", envBuf, sizeof(envBuf));
    if (n > 0 && n < sizeof(envBuf)) return std::string(envBuf, n);
    wchar_t localApp[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localApp))) {
        std::wstring path = std::wstring(localApp) + L"\\MinecraftUI\\discord_client_id.txt";
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            char buf[64]{};
            DWORD read = 0;
            ReadFile(f, buf, sizeof(buf) - 1, &read, nullptr);
            CloseHandle(f);
            std::string s(buf, read);
            while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
            if (!s.empty()) return s;
        }
    }
    return kDefaultDiscordClientId;
}

bool DownloadHttpsBytes(const std::wstring& host, const std::wstring& path, std::vector<uint8_t>& out) {
    HINTERNET hSession = WinHttpOpen(L"MinecraftLauncher/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSession) return false;
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hReq = hConnect ? WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    bool ok = false;
    if (hReq && WinHttpSendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr) && status == 200) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                size_t cur = out.size();
                if (cur + avail > 4 * 1024 * 1024) break;
                out.resize(cur + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, out.data() + cur, avail, &read)) break;
                out.resize(cur + read);
            }
            ok = !out.empty();
        }
    }
    if (hReq) WinHttpCloseHandle(hReq);
    if (hConnect) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool DecodeImageRgbaWic(const std::vector<uint8_t>& encoded, std::vector<uint8_t>& rgba, UINT& outW, UINT& outH) {
    if (encoded.empty()) return false;
    bool comInit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory((BYTE*)encoded.data(), (DWORD)encoded.size())) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&outW, &outH)) && outW > 0 && outH > 0) {
        rgba.resize((size_t)outW * outH * 4);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, outW * 4, (UINT)rgba.size(), rgba.data()));
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (comInit) CoUninitialize();
    return ok;
}

void FetchDiscordProfile(DiscordProfile* profile) {
    std::string clientId = ResolveDiscordClientId();
    if (clientId.empty()) return;
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 10; ++i) {
        std::wstring pipeName = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        pipe = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) break;
    }
    if (pipe == INVALID_HANDLE_VALUE) return;

    std::string payload = nlohmann::json({{"v", 1}, {"client_id", clientId}}).dump();
    uint32_t hdr[2] = { 0, (uint32_t)payload.size() };
    DWORD written = 0;
    bool sent = WriteFile(pipe, hdr, sizeof(hdr), &written, nullptr) && written == sizeof(hdr) &&
                WriteFile(pipe, payload.data(), (DWORD)payload.size(), &written, nullptr) && written == payload.size();
    std::string resp;
    if (sent) {
        uint32_t rhdr[2]{};
        DWORD read = 0;
        if (ReadFile(pipe, rhdr, sizeof(rhdr), &read, nullptr) && read == sizeof(rhdr) && rhdr[1] > 0 && rhdr[1] < 65536) {
            resp.resize(rhdr[1]);
            DWORD total = 0;
            while (total < rhdr[1]) {
                DWORD chunk = 0;
                if (!ReadFile(pipe, resp.data() + total, rhdr[1] - total, &chunk, nullptr) || chunk == 0) break;
                total += chunk;
            }
            if (total != rhdr[1]) resp.clear();
        }
    }
    CloseHandle(pipe);
    if (resp.empty()) return;

    try {
        auto j = nlohmann::json::parse(resp);
        if (!j.contains("data") || !j["data"].contains("user")) return;
        const auto& user = j["data"]["user"];
        std::string name;
        if (user.contains("global_name") && user["global_name"].is_string()) name = user["global_name"].get<std::string>();
        if (name.empty() && user.contains("username") && user["username"].is_string()) name = user["username"].get<std::string>();
        std::string uid = (user.contains("id") && user["id"].is_string()) ? user["id"].get<std::string>() : "";
        std::string av = (user.contains("avatar") && user["avatar"].is_string()) ? user["avatar"].get<std::string>() : "";
        std::vector<uint8_t> rgba;
        UINT w = 0, h = 0;
        if (!uid.empty() && !av.empty()) {
            std::wstring path = L"/avatars/" + std::wstring(uid.begin(), uid.end()) + L"/" + std::wstring(av.begin(), av.end()) + L".png?size=128";
            std::vector<uint8_t> png;
            if (DownloadHttpsBytes(L"cdn.discordapp.com", path, png)) {
                DecodeImageRgbaWic(png, rgba, w, h);
            }
        }
        std::lock_guard<std::mutex> lk(profile->mu);
        profile->displayName = name;
        profile->online = !name.empty();
        if (!rgba.empty() && w > 0 && h > 0) {
            profile->avatarRgba = std::move(rgba);
            profile->avatarW = w;
            profile->avatarH = h;
        }
        profile->loaded = true;
    } catch (...) {}
}

void CreateRtv() {
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
}

void CleanupRtv() {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
}

bool CreateD3D(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = kWinW;
    sd.BufferDesc.Height = kWinH;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate = { 60, 1 };
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl{};
    const D3D_FEATURE_LEVEL fls[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, fls, 2,
        D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl, &g_ctx);
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, fls, 2,
            D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl, &g_ctx);
    }
    if (FAILED(hr)) return false;
    CreateRtv();
    return true;
}

void CleanupD3D() {
    if (g_logoTex) { g_logoTex->Release(); g_logoTex = nullptr; }
    if (g_avatarTex) { g_avatarTex->Release(); g_avatarTex = nullptr; }
    if (g_discordAvatarTex) { g_discordAvatarTex->Release(); g_discordAvatarTex = nullptr; }
    CleanupRtv();
    if (g_swap) { g_swap->Release(); g_swap = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

ID3D11ShaderResourceView* CreateRgbaTexture(const unsigned char* rgba, int w, int h) {
    if (!g_device || !rgba || w <= 0 || h <= 0) return nullptr;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = (UINT)w;
    desc.Height = (UINT)h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba;
    init.SysMemPitch = (UINT)(w * 4);

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_device->CreateTexture2D(&desc, &init, &tex)) || !tex) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ID3D11ShaderResourceView* srv = nullptr;
    g_device->CreateShaderResourceView(tex, &srvDesc, &srv);
    tex->Release();
    return srv;
}

bool CaptureLauncherBmp() {
    if (!g_swap || !g_device || !g_ctx) return false;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) || !back) return false;
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(g_device->CreateTexture2D(&desc, nullptr, &staging)) || !staging) {
        back->Release();
        return false;
    }
    g_ctx->CopyResource(staging, back);
    back->Release();

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(g_ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
        staging->Release();
        return false;
    }

    const int w = (int)desc.Width;
    const int h = (int)desc.Height;
    const int rowBytes = w * 3;
    const int stride = (rowBytes + 3) & ~3;
    std::vector<unsigned char> pixels((size_t)stride * h, 0);
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = (const unsigned char*)mapped.pData + (size_t)(h - 1 - y) * mapped.RowPitch;
        unsigned char* dst = pixels.data() + (size_t)y * stride;
        for (int x = 0; x < w; ++x) {
            dst[x * 3 + 0] = src[x * 4 + 2];
            dst[x * 3 + 1] = src[x * 4 + 1];
            dst[x * 3 + 2] = src[x * 4 + 0];
        }
    }
    g_ctx->Unmap(staging, 0);
    staging->Release();

    BITMAPFILEHEADER bfh{};
    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + (DWORD)pixels.size();

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = w;
    bih.biHeight = h;
    bih.biPlanes = 1;
    bih.biBitCount = 24;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = (DWORD)pixels.size();

    FILE* f = std::fopen("launcher-preview.bmp", "wb");
    if (!f) return false;
    std::fwrite(&bfh, sizeof(bfh), 1, f);
    std::fwrite(&bih, sizeof(bih), 1, f);
    std::fwrite(pixels.data(), 1, pixels.size(), f);
    std::fclose(f);
    return true;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;
    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) return 0;
        if (g_swap) {
            CleanupRtv();
            g_swap->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            CreateRtv();
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

std::wstring GetKeyFilePath() {
    wchar_t localApp[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localApp))) {
        std::wstring dir = std::wstring(localApp) + L"\\MinecraftUI";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\launcher_key.txt";
    }
    return {};
}

std::string LoadSavedKey() {
    std::wstring path = GetKeyFilePath();
    if (path.empty()) return kDefaultKey;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return kDefaultKey;
    char buf[128]{};
    DWORD read = 0;
    ReadFile(f, buf, sizeof(buf) - 1, &read, nullptr);
    CloseHandle(f);
    std::string s(buf, read);
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s.empty() ? std::string(kDefaultKey) : s;
}

void SaveKey(const std::string& key) {
    std::wstring path = GetKeyFilePath();
    if (path.empty()) return;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(f, key.data(), (DWORD)key.size(), &written, nullptr);
    CloseHandle(f);
}

void CleanupAppDataAndTemp() {
    std::error_code ec;
    wchar_t localApp[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localApp))) {
        std::filesystem::path appDir = std::filesystem::path(localApp) / L"MinecraftUI";
        std::filesystem::remove_all(appDir, ec);
    }
    wchar_t tempDir[MAX_PATH]{};
    DWORD tempLen = GetTempPathW(MAX_PATH, tempDir);
    if (tempLen > 0 && tempLen < MAX_PATH) {
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(tempDir), ec)) {
            std::wstring name = entry.path().filename().wstring();
            if (name.rfind(L"MinecraftUI-", 0) != 0) continue;
            if (entry.is_directory(ec)) {
                std::filesystem::remove_all(entry.path(), ec);
            } else if (entry.is_regular_file(ec) &&
                (entry.path().extension() == L".log" || entry.path().extension() == L".dll")) {
                std::filesystem::remove(entry.path(), ec);
            }
        }
    }
}

void ScheduleSelfDelete() {
    wchar_t exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;

    wchar_t cmdPath[MAX_PATH]{};
    UINT sysLen = GetSystemDirectoryW(cmdPath, MAX_PATH);
    if (sysLen > 0 && sysLen + 8 < MAX_PATH) {
        std::wstring cmdExe = std::wstring(cmdPath) + L"\\cmd.exe";
        std::wstring args = L"\"" + cmdExe + L"\" /c ping -n 2 127.0.0.1 >nul & del /f /q \"" + std::wstring(exePath) + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(cmdExe.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return;
        }
    }
    MoveFileExW(exePath, nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

std::string MaskKey(const std::string& key) {
    if (key.empty()) return "eva-*****-**************_************";
    std::string out;
    out.reserve(key.size());
    size_t keep = std::min<size_t>(4, key.size());
    for (size_t i = 0; i < key.size(); ++i) {
        if (i < keep || key[i] == '-' || key[i] == '_') out.push_back(key[i]);
        else out.push_back('*');
    }
    return out;
}

ImU32 MulAlpha(ImU32 col, float a) {
    int alpha = (int)(((col >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a, 0.f, 1.f));
    return (col & ~IM_COL32_A_MASK) | ((ImU32)alpha << IM_COL32_A_SHIFT);
}

void DrawWatermark(ImDrawList* draw, ImFont* font, float alpha) {
    const char* text = "EVALATE";
    const float fontSize = 68.f;
    ImVec2 sz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, text);
    ImVec2 pos((kWinW - sz.x) * 0.5f, (kWinH - sz.y) * 0.5f - 10.f);
    int vtxStart = draw->VtxBuffer.Size;
    draw->AddText(font, fontSize, pos, IM_COL32(47, 49, 46, (int)(255 * alpha)), text);
    int vtxEnd = draw->VtxBuffer.Size;

    for (int i = vtxStart; i < vtxEnd; ++i) {
        float t = std::clamp((draw->VtxBuffer[i].pos.x - pos.x) / std::max(sz.x, 1.f), 0.f, 1.f);
        float k = 1.f - t * 0.72f;
        int r = (int)((29 + 18 * k));
        int g = (int)((30 + 19 * k));
        int b = (int)((28 + 18 * k));
        int a = (int)(255.f * alpha);
        draw->VtxBuffer[i].col = IM_COL32(r, g, b, a);
    }
}

void DrawUpdatePill(ImDrawList* draw, ImFont* font, float alpha) {
    ImVec2 tsz = font->CalcTextSizeA(13.5f, FLT_MAX, 0.f, kVersionText);
    float pw = tsz.x + 20.f;
    float ph = 24.f;
    ImVec2 p0(kWinW - 76.f - pw, 13.f);
    ImVec2 p1(p0.x + pw, p0.y + ph);
    draw->AddRectFilled(p0, p1, MulAlpha(IM_COL32(35, 37, 34, 255), alpha), 7.f);
    draw->AddRect(p0, p1, MulAlpha(IM_COL32(255, 255, 255, 16), alpha), 7.f);
    draw->AddText(font, 13.5f, ImVec2(p0.x + (pw - tsz.x) * 0.5f, p0.y + (ph - tsz.y) * 0.5f),
        MulAlpha(IM_COL32(158, 166, 155, 255), alpha), kVersionText);
}

enum class Stage { Loading, Login, Main };

struct InjectState {
    std::atomic<bool> running{ false };
    std::atomic<int> resultCode{ -1 };
    std::mutex mu;
    std::string message;
};
}

namespace LauncherGui {
int Run(bool loaderMode, InjectFn injectFn, int captureStage) {
    WNDCLASSEXW wc{ sizeof(WNDCLASSEXW), CS_CLASSDC, WndProc, 0, 0, GetModuleHandleW(nullptr),
        nullptr, LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)), nullptr, nullptr, L"EvalateLauncherWnd", nullptr };
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int wx = wa.left + ((wa.right - wa.left) - kWinW) / 2;
    int wy = wa.top + ((wa.bottom - wa.top) - kWinH) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_APPWINDOW, wc.lpszClassName, L"Evalate",
        WS_POPUP | WS_VISIBLE, wx, wy, kWinW, kWinH,
        nullptr, nullptr, wc.hInstance, nullptr);

    HRGN rgn = CreateRoundRectRgn(0, 0, kWinW + 1, kWinH + 1, (int)(kCornerR * 2), (int)(kCornerR * 2));
    SetWindowRgn(hwnd, rgn, TRUE);

    if (!CreateD3D(hwnd)) {
        CleanupD3D();
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    g_logoTex = CreateRgbaTexture(ProfileAssets::LogoRgba, ProfileAssets::LogoW, ProfileAssets::LogoH);
    g_avatarTex = CreateRgbaTexture(ProfileAssets::AvatarRgba, ProfileAssets::AvatarW, ProfileAssets::AvatarH);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ImFontConfig cfg{};
    cfg.FontDataOwnedByAtlas = false;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    ImFont* fontRegular = io.Fonts->AddFontFromMemoryTTF(
        (void*)vanish_inter_regular, sizeof(vanish_inter_regular), 14.f, &cfg, io.Fonts->GetGlyphRangesCyrillic());
    ImFont* fontMedium = io.Fonts->AddFontFromMemoryTTF(
        (void*)vanish_inter_medium, sizeof(vanish_inter_medium), 15.f, &cfg, io.Fonts->GetGlyphRangesCyrillic());

    static const ImWchar watermarkRanges[] = { 0x0020, 0x007E, 0 };
    ImFontConfig wcfg{};
    wcfg.FontDataOwnedByAtlas = false;
    wcfg.OversampleH = 2;
    wcfg.OversampleV = 2;
    ImFont* fontWatermark = io.Fonts->AddFontFromMemoryTTF(
        (void*)vanish_inter_semibold, sizeof(vanish_inter_semibold), 68.f, &wcfg, watermarkRanges);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_ctx);

    Stage stage = Stage::Loading;
    float loadProgress = 0.f;
    float stageFade = 1.f;
    float keyErrorTimer = 0.f;
    bool editingKey = false;
    std::string savedKey = LoadSavedKey();
    char keyBuf[128]{};
    std::snprintf(keyBuf, sizeof(keyBuf), "%s", savedKey.c_str());

    if (captureStage == 0) { stage = Stage::Loading; loadProgress = 0.89f; }
    else if (captureStage == 1) { stage = Stage::Login; loadProgress = 1.f; }
    else if (captureStage == 2) { stage = Stage::Main; loadProgress = 1.f; }

    InjectState inj;
    auto discord = std::make_shared<DiscordProfile>();
    std::thread([discord]() { FetchDiscordProfile(discord.get()); }).detach();
    bool dragging = false;
    POINT dragStartCursor{};
    RECT dragStartWin{};
    bool running = true;
    bool uninstallRequested = false;
    float closeAfterInjectTimer = -1.f;
    int captureFrames = 0;

    while (running) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (GetAsyncKeyState(VK_ESCAPE) & 0x0001) {
            if (!editingKey && captureStage < 0) running = false;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        float dt = std::clamp(io.DeltaTime, 0.001f, 0.05f);
        if (captureStage < 0) {
            if (stage == Stage::Loading) {
                loadProgress = std::min(1.f, loadProgress + dt * 0.65f);
                if (loadProgress >= 1.f) {
                    stage = Stage::Login;
                    stageFade = 0.f;
                }
            }
            stageFade = std::min(1.f, stageFade + dt * 4.5f);
        } else {
            stageFade = 1.f;
        }
        if (keyErrorTimer > 0.f) keyErrorTimer = std::max(0.f, keyErrorTimer - dt);

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)kWinW, (float)kWinH));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::Begin("##LauncherRoot", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar(2);

        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(ImVec2(0, 0), ImVec2((float)kWinW, (float)kWinH), IM_COL32(28, 29, 27, 255), kCornerR);
        draw->AddRect(ImVec2(0.5f, 0.5f), ImVec2(kWinW - 0.5f, kWinH - 0.5f), IM_COL32(255, 255, 255, 16), kCornerR);

        if (g_logoTex) {
            draw->AddImage((ImTextureID)g_logoTex, ImVec2(24.f, 20.f), ImVec2(60.f, 56.f),
                ImVec2(0, 0), ImVec2(1, 1), IM_COL32(128, 132, 124, 210));
        }

        {
            const float btnSz = 22.f;
            const float minX = kWinW - 64.f, minY = 14.f;
            const float clsX = kWinW - 36.f, clsY = 14.f;

            ImGui::SetCursorPos(ImVec2(minX, minY));
            bool minClicked = ImGui::InvisibleButton("##MinBtn", ImVec2(btnSz, btnSz));
            bool minHov = ImGui::IsItemHovered();
            if (minHov) {
                draw->AddRectFilled(ImVec2(minX, minY), ImVec2(minX + btnSz, minY + btnSz), IM_COL32(255, 255, 255, 18), 6.f);
            }
            ImU32 minCol = minHov ? IM_COL32(215, 222, 212, 240) : IM_COL32(142, 148, 140, 200);
            draw->AddLine(ImVec2(minX + 6.f, minY + btnSz * 0.5f + 1.f), ImVec2(minX + btnSz - 6.f, minY + btnSz * 0.5f + 1.f), minCol, 1.5f);
            if (minClicked && captureStage < 0) {
                ShowWindow(hwnd, SW_MINIMIZE);
            }

            ImGui::SetCursorPos(ImVec2(clsX, clsY));
            bool clsClicked = ImGui::InvisibleButton("##CloseBtn", ImVec2(btnSz, btnSz));
            bool clsHov = ImGui::IsItemHovered();
            if (clsHov) {
                draw->AddRectFilled(ImVec2(clsX, clsY), ImVec2(clsX + btnSz, clsY + btnSz), IM_COL32(180, 56, 62, 110), 6.f);
            }
            ImU32 clsCol = clsHov ? IM_COL32(236, 140, 144, 245) : IM_COL32(142, 148, 140, 200);
            ImVec2 c(clsX + btnSz * 0.5f, clsY + btnSz * 0.5f);
            draw->AddLine(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), clsCol, 1.5f);
            draw->AddLine(ImVec2(c.x + 4.5f, c.y - 4.5f), ImVec2(c.x - 4.5f, c.y + 4.5f), clsCol, 1.5f);
            if (clsClicked && captureStage < 0) {
                running = false;
            }
        }

        DrawWatermark(draw, fontWatermark, 1.f);

        if (stage == Stage::Loading) {
            DrawUpdatePill(draw, fontMedium, stageFade);

            int pct = (int)std::round(loadProgress * 100.f);
            char pctBuf[16]{};
            std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", pct);
            ImVec2 psz = fontMedium->CalcTextSizeA(13.5f, FLT_MAX, 0.f, pctBuf);
            float pw = std::max(48.f, psz.x + 20.f);
            float ph = 26.f;
            float barX = 28.f;
            float barW = kWinW - 56.f;
            float barY = kWinH - 36.f;
            float barH = 8.f;

            ImVec2 pp0(barX + barW - pw, barY - ph - 10.f);
            ImVec2 pp1(pp0.x + pw, pp0.y + ph);
            draw->AddRectFilled(pp0, pp1, MulAlpha(IM_COL32(35, 37, 34, 255), stageFade), 7.f);
            draw->AddRect(pp0, pp1, MulAlpha(IM_COL32(255, 255, 255, 14), stageFade), 7.f);
            draw->AddText(fontMedium, 13.5f,
                ImVec2(pp0.x + (pw - psz.x) * 0.5f, pp0.y + (ph - psz.y) * 0.5f),
                MulAlpha(IM_COL32(160, 168, 157, 255), stageFade), pctBuf);

            draw->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barW, barY + barH),
                MulAlpha(IM_COL32(36, 38, 35, 255), stageFade), 4.f);
            float fillW = std::max(barH, barW * loadProgress);
            draw->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + fillW, barY + barH),
                MulAlpha(IM_COL32(124, 132, 121, 255), stageFade), 4.f);
        } else if (stage == Stage::Login) {
            const float boxW = 284.f;
            const float boxH = 34.f;
            const float boxX = (kWinW - boxW) * 0.5f;
            const float boxY = 236.f;
            ImVec2 b0(boxX, boxY), b1(boxX + boxW, boxY + boxH);
            bool boxHovered = ImGui::IsMouseHoveringRect(b0, b1);

            ImU32 borderCol = keyErrorTimer > 0.f
                ? IM_COL32(165, 80, 80, 220)
                : (editingKey ? IM_COL32(82, 98, 77, 220) : IM_COL32(255, 255, 255, boxHovered ? 28 : 16));
            draw->AddRectFilled(b0, b1, MulAlpha(IM_COL32(35, 37, 34, 255), stageFade), 8.f);
            draw->AddRect(b0, b1, MulAlpha(borderCol, stageFade), 8.f);

            if (!editingKey) {
                std::string shown = std::string("Key: ") + MaskKey(keyBuf);
                ImVec2 tsz = fontMedium->CalcTextSizeA(14.f, FLT_MAX, 0.f, shown.c_str());
                draw->AddText(fontMedium, 14.f,
                    ImVec2(boxX + (boxW - tsz.x) * 0.5f, boxY + (boxH - tsz.y) * 0.5f),
                    MulAlpha(IM_COL32(154, 162, 151, 255), stageFade), shown.c_str());
                ImGui::SetCursorPos(b0);
                if (ImGui::InvisibleButton("##KeyMaskBtn", ImVec2(boxW, boxH))) {
                    editingKey = true;
                }
            } else {
                draw->AddText(fontMedium, 14.f, ImVec2(boxX + 12.f, boxY + 9.5f),
                    MulAlpha(IM_COL32(130, 138, 127, 255), stageFade), "Key:");
                ImGui::SetCursorPos(ImVec2(boxX + 46.f, boxY + 7.f));
                ImGui::PushFont(fontMedium);
                ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(175, 183, 172, 255));
                ImGui::SetNextItemWidth(boxW - 56.f);
                ImGui::SetKeyboardFocusHere();
                bool enter = ImGui::InputText("##KeyInput", keyBuf, sizeof(keyBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (!ImGui::IsItemActive() && ImGui::IsMouseClicked(0) && !boxHovered) {
                    editingKey = false;
                }
                ImGui::PopStyleColor(2);
                ImGui::PopFont();
                if (enter) {
                    if (std::strlen(keyBuf) >= 4) {
                        SaveKey(keyBuf);
                        editingKey = false;
                        stage = Stage::Main;
                        stageFade = 0.f;
                    } else {
                        keyErrorTimer = 1.2f;
                    }
                }
            }

            const float btnW = 96.f;
            const float btnH = 30.f;
            const float btnX = (kWinW - btnW) * 0.5f;
            const float btnY = boxY + boxH + 14.f;
            ImGui::SetCursorPos(ImVec2(btnX, btnY));
            bool clicked = ImGui::InvisibleButton("##LoginBtn", ImVec2(btnW, btnH));
            bool btnHov = ImGui::IsItemHovered();
            bool btnAct = ImGui::IsItemActive();
            ImU32 btnFill = btnAct ? IM_COL32(36, 43, 33, 255) : (btnHov ? IM_COL32(50, 60, 46, 255) : IM_COL32(42, 50, 39, 255));
            draw->AddRectFilled(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH), MulAlpha(btnFill, stageFade), 8.f);
            draw->AddRect(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH), MulAlpha(IM_COL32(60, 72, 56, 255), stageFade), 8.f);
            ImVec2 lsz = fontMedium->CalcTextSizeA(14.f, FLT_MAX, 0.f, "Login");
            draw->AddText(fontMedium, 14.f,
                ImVec2(btnX + (btnW - lsz.x) * 0.5f, btnY + (btnH - lsz.y) * 0.5f),
                MulAlpha(IM_COL32(166, 177, 162, 255), stageFade), "Login");

            if (clicked) {
                if (std::strlen(keyBuf) >= 4) {
                    SaveKey(keyBuf);
                    editingKey = false;
                    stage = Stage::Main;
                    stageFade = 0.f;
                } else {
                    keyErrorTimer = 1.2f;
                }
            }
        } else if (stage == Stage::Main) {
            DrawUpdatePill(draw, fontMedium, stageFade);

            std::string statusText;
            {
                std::lock_guard<std::mutex> lk(inj.mu);
                statusText = inj.message;
            }
            if (!statusText.empty()) {
                ImVec2 ssz = fontRegular->CalcTextSizeA(13.f, FLT_MAX, 0.f, statusText.c_str());
                int res = inj.resultCode.load();
                ImU32 scol = inj.running.load() ? IM_COL32(158, 166, 155, 255)
                    : (res == 0 ? IM_COL32(138, 184, 134, 255) : IM_COL32(204, 118, 118, 255));
                draw->AddText(fontRegular, 13.f, ImVec2((kWinW - ssz.x) * 0.5f, 224.f), MulAlpha(scol, stageFade), statusText.c_str());
            }

            const float avX = 26.f;
            const float avY = kWinH - 58.f;
            const float avSz = 34.f;
            std::string profName = "lendgraph";
            bool profOnline = false;
            {
                std::lock_guard<std::mutex> lk(discord->mu);
                if (discord->loaded && !discord->displayName.empty()) {
                    profName = discord->displayName;
                    profOnline = discord->online;
                }
                if (!discord->texUploaded && !discord->avatarRgba.empty() && discord->avatarW > 0 && discord->avatarH > 0) {
                    if (g_discordAvatarTex) { g_discordAvatarTex->Release(); g_discordAvatarTex = nullptr; }
                    g_discordAvatarTex = CreateRgbaTexture(discord->avatarRgba.data(), (int)discord->avatarW, (int)discord->avatarH);
                    discord->texUploaded = true;
                }
            }
            ID3D11ShaderResourceView* avTex = g_discordAvatarTex ? g_discordAvatarTex : g_avatarTex;
            if (avTex) {
                draw->AddImageRounded((ImTextureID)avTex,
                    ImVec2(avX, avY), ImVec2(avX + avSz, avY + avSz),
                    ImVec2(0, 0), ImVec2(1, 1), MulAlpha(IM_COL32_WHITE, stageFade), avSz * 0.5f);
            }
            draw->AddText(fontMedium, 15.f, ImVec2(avX + avSz + 10.f, avY + 1.f),
                MulAlpha(IM_COL32(160, 168, 157, 255), stageFade), profName.c_str());
            if (profOnline) {
                draw->AddCircleFilled(ImVec2(avX + avSz + 14.f, avY + 24.f), 3.5f,
                    MulAlpha(IM_COL32(67, 181, 129, 255), stageFade), 12);
                draw->AddText(fontRegular, 12.f, ImVec2(avX + avSz + 22.f, avY + 18.f),
                    MulAlpha(IM_COL32(106, 112, 104, 255), stageFade), "в сети");
            } else {
                draw->AddText(fontRegular, 12.f, ImVec2(avX + avSz + 10.f, avY + 18.f),
                    MulAlpha(IM_COL32(106, 112, 104, 255), stageFade), "uid:1");
            }

            const bool busy = inj.running.load();
            const int resCode = inj.resultCode.load();
            const char* btnLabel = busy ? "Injecting..." : (resCode == 0 ? "Injected" : "Inject for game");
            const float btnW = 148.f;
            const float btnH = 34.f;
            const float btnX = kWinW - 26.f - btnW;
            const float btnY = kWinH - 58.f;

            const float rstW = 92.f;
            const float rstH = 34.f;
            const float rstX = btnX - 10.f - rstW;
            const float rstY = btnY;
            ImGui::SetCursorPos(ImVec2(rstX, rstY));
            bool rstClicked = ImGui::InvisibleButton("##UninstallBtn", ImVec2(rstW, rstH));
            bool rstHov = ImGui::IsItemHovered();
            bool rstAct = ImGui::IsItemActive();
            ImU32 rstFill = busy ? IM_COL32(34, 38, 33, 255)
                : (rstAct ? IM_COL32(48, 24, 26, 255) : (rstHov ? IM_COL32(64, 30, 34, 255) : IM_COL32(44, 24, 26, 255)));
            draw->AddRectFilled(ImVec2(rstX, rstY), ImVec2(rstX + rstW, rstY + rstH), MulAlpha(rstFill, stageFade), 8.f);
            draw->AddRect(ImVec2(rstX, rstY), ImVec2(rstX + rstW, rstY + rstH), MulAlpha(IM_COL32(95, 42, 46, 220), stageFade), 8.f);
            ImVec2 rsz = fontMedium->CalcTextSizeA(14.f, FLT_MAX, 0.f, "Uninstall");
            draw->AddText(fontMedium, 14.f,
                ImVec2(rstX + (rstW - rsz.x) * 0.5f, rstY + (rstH - rsz.y) * 0.5f),
                MulAlpha(IM_COL32(214, 112, 118, 255), stageFade), "Uninstall");
            if (rstClicked && !busy && captureStage < 0) {
                uninstallRequested = true;
                running = false;
            }

            ImGui::SetCursorPos(ImVec2(btnX, btnY));
            bool clicked = ImGui::InvisibleButton("##InjectBtn", ImVec2(btnW, btnH));
            bool btnHov = ImGui::IsItemHovered();
            bool btnAct = ImGui::IsItemActive();
            ImU32 btnFill = busy ? IM_COL32(34, 38, 33, 255)
                : (btnAct ? IM_COL32(36, 43, 33, 255) : (btnHov ? IM_COL32(50, 60, 46, 255) : IM_COL32(42, 50, 39, 255)));
            draw->AddRectFilled(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH), MulAlpha(btnFill, stageFade), 8.f);
            draw->AddRect(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH), MulAlpha(IM_COL32(60, 72, 56, 255), stageFade), 8.f);

            ImVec2 bsz = fontMedium->CalcTextSizeA(14.f, FLT_MAX, 0.f, btnLabel);
            draw->AddText(fontMedium, 14.f,
                ImVec2(btnX + (btnW - bsz.x) * 0.5f, btnY + (btnH - bsz.y) * 0.5f),
                MulAlpha(IM_COL32(166, 177, 162, 255), stageFade), btnLabel);

            if (clicked && !busy && injectFn) {
                inj.running.store(true);
                inj.resultCode.store(-1);
                {
                    std::lock_guard<std::mutex> lk(inj.mu);
                    inj.message = "Looking for Minecraft 1.21.11...";
                }
                std::thread([loaderMode, injectFn, &inj]() {
                    std::string out;
                    int r = injectFn(loaderMode, &out);
                    {
                        std::lock_guard<std::mutex> lk(inj.mu);
                        inj.message = out;
                    }
                    inj.resultCode.store(r);
                    inj.running.store(false);
                }).detach();
            }
            if (!busy && resCode == 0 && captureStage < 0) {
                if (closeAfterInjectTimer < 0.f) closeAfterInjectTimer = 0.35f;
                else {
                    closeAfterInjectTimer -= dt;
                    if (closeAfterInjectTimer <= 0.f) running = false;
                }
            }
        }

        if (ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() && captureStage < 0) {
            dragging = true;
            GetCursorPos(&dragStartCursor);
            GetWindowRect(hwnd, &dragStartWin);
        }
        if (dragging) {
            if (ImGui::IsMouseDown(0)) {
                POINT cur{};
                GetCursorPos(&cur);
                SetWindowPos(hwnd, nullptr,
                    dragStartWin.left + (cur.x - dragStartCursor.x),
                    dragStartWin.top + (cur.y - dragStartCursor.y),
                    0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                dragging = false;
            }
        }

        ImGui::End();
        ImGui::Render();

        const float clearCol[4] = { 0.11f, 0.114f, 0.106f, 1.f };
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clearCol);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        if (captureStage >= 0) {
            if (++captureFrames >= 5) {
                CaptureLauncherBmp();
                running = false;
            }
            g_swap->Present(0, 0);
        } else {
            g_swap->Present(1, 0);
        }
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    if (uninstallRequested) {
        CleanupAppDataAndTemp();
        ScheduleSelfDelete();
    }
    return 0;
}
}
