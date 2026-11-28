// language: C++, file: main.cpp, target: Windows 10/11 x64, MSVC
#define NOMINMAX
#include <Windows.h>
#include <d3d11.h>
#include <tchar.h>
#include <cstring>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "menu.h"
#include "dexter.h"
#include "assets/IconsFontAwesome4.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

static ID3D11Device* g_pd3dDevice = nullptr;
static ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
static IDXGISwapChain* g_pSwapChain = nullptr;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

static HWND g_hwnd = nullptr;

static HWND    g_overlayHwnd = nullptr;
static HDC     g_hdcBuffer = nullptr;
static HBITMAP g_hbmBuffer = nullptr;
static RECT    g_gameBounds = {};
#define OVERLAY_TIMER_ID 1

bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
void CreateRenderTarget();
void CleanupRenderTarget();
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
    case WM_SIZE:
        if (g_pd3dDevice != nullptr && wParam != SIZE_MINIMIZED) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0,
                (UINT)LOWORD(lParam), (UINT)HIWORD(lParam),
                DXGI_FORMAT_UNKNOWN, 0);
            CreateRenderTarget();
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hdcBuffer = CreateCompatibleDC(NULL);
        g_hbmBuffer = CreateCompatibleBitmap(
            GetDC(hWnd), g_gameBounds.right, g_gameBounds.bottom);
        SelectObject(g_hdcBuffer, g_hbmBuffer);
        SetWindowLongW(hWnd, GWL_EXSTYLE,
            GetWindowLongW(hWnd, GWL_EXSTYLE) | WS_EX_LAYERED);
        SetLayeredWindowAttributes(hWnd, RGB(255, 255, 255), 0, LWA_COLORKEY);
        SetTimer(hWnd, OVERLAY_TIMER_ID, 1000 / 60, NULL);
        return 0;
    }
    case WM_TIMER: {
        if (wParam == OVERLAY_TIMER_ID) {
            HWND fg = GetForegroundWindow();
            if (fg == Dexter::GameWindow() || fg == g_hwnd)
                InvalidateRect(hWnd, NULL, FALSE);
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        FillRect(g_hdcBuffer, &ps.rcPaint, (HBRUSH)GetStockObject(WHITE_BRUSH));
        HWND fg = GetForegroundWindow();
        if (fg == Dexter::GameWindow() || fg == g_hwnd)
            Dexter::DrawESP(g_hdcBuffer, g_gameBounds.right, g_gameBounds.bottom);
        BitBlt(hdc, 0, 0, g_gameBounds.right, g_gameBounds.bottom,
            g_hdcBuffer, 0, 0, SRCCOPY);
        EndPaint(hWnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hWnd, OVERLAY_TIMER_ID);
        if (g_hdcBuffer) { DeleteDC(g_hdcBuffer); g_hdcBuffer = nullptr; }
        if (g_hbmBuffer) { DeleteObject(g_hbmBuffer); g_hbmBuffer = nullptr; }
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = {
        D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0,
    };
    if (D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
        nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION,
        &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel,
        &g_pd3dDeviceContext) != S_OK)
        return false;

    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release();        g_pd3dDevice = nullptr; }
}

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, PSTR, int) {

    char exePath[MAX_PATH];
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    char* slash = strrchr(exePath, '\\');
    if (slash) { *(slash + 1) = 0; SetCurrentDirectoryA(exePath); }

    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L,
        hInstance, nullptr, nullptr, nullptr, nullptr,
        L"ViperCodeClass", nullptr };
    ::RegisterClassExW(&wc);

    WNDCLASSEXW owc = {};
    owc.cbSize = sizeof(owc);
    owc.style = CS_HREDRAW | CS_VREDRAW;
    owc.lpfnWndProc = OverlayWndProc;
    owc.hInstance = hInstance;
    owc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    owc.lpszClassName = L"DexterOverlayClass";
    ::RegisterClassExW(&owc);

    RECT rc = { 0, 0, 1200, 800 };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = ::CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"ViperCode",
        WS_OVERLAPPEDWINDOW,
        100, 100, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance, nullptr);

    if (!CreateDeviceD3D(g_hwnd)) {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, hInstance);
        ::UnregisterClassW(owc.lpszClassName, hInstance);
        return 1;
    }

    ::ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImFontConfig cfg;
    io.Fonts->AddFontFromFileTTF("assets/font.ttf", 18.0f);
    cfg.MergeMode = true;
    cfg.GlyphMinAdvanceX = 18.0f;
    static const ImWchar icon_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
    io.Fonts->AddFontFromFileTTF("assets/fa-solid.ttf", 16.0f, &cfg, icon_ranges);

    ViperCode::InitStyle();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    ViperCode::InitAssets(g_pd3dDevice);

    Dexter::Initialize();

    bool last_menu_visible = true;

    MSG msg;
    ZeroMemory(&msg, sizeof(msg));
    while (msg.message != WM_QUIT) {
        // ---- polling primeiro: nunca pula, nunca passa fome ----
        ViperCode::PollInput();

        // ---- sincroniza visibilidade da janela IMEDIATAMENTE ----
        bool menu_visible = false, overlay_enabled = false;
        ViperCode::GetWindowState(menu_visible, overlay_enabled);
        if (menu_visible != last_menu_visible) {
            ::ShowWindow(g_hwnd, menu_visible ? SW_SHOW : SW_HIDE);
            last_menu_visible = menu_visible;
        }

        if (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            continue;
        }

        if (!g_overlayHwnd && Dexter::IsAttached()) {
            HWND fg = GetForegroundWindow();
            if (fg == Dexter::GameWindow()) {
                GetClientRect(fg, &g_gameBounds);
                if (g_gameBounds.right > 0 && g_gameBounds.bottom > 0) {
                    g_overlayHwnd = ::CreateWindowExW(
                        WS_EX_TRANSPARENT | WS_EX_TOPMOST |
                        WS_EX_LAYERED | WS_EX_TOOLWINDOW,
                        owc.lpszClassName, L"DexterOverlay", WS_POPUP,
                        0, 0, g_gameBounds.right, g_gameBounds.bottom,
                        nullptr, nullptr, hInstance, nullptr);
                    if (g_overlayHwnd) {
                        ::SetWindowPos(g_overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        ::ShowWindow(g_overlayHwnd, SW_SHOW);
                    }
                }
            }
        }

        if (g_overlayHwnd && Dexter::IsAttached()) {
            RECT now{};
            if (GetClientRect(Dexter::GameWindow(), &now) &&
                (now.right != g_gameBounds.right || now.bottom != g_gameBounds.bottom)) {
                ::DestroyWindow(g_overlayHwnd);
                g_overlayHwnd = nullptr;
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ViperCode::Render();

        ImGui::Render();
        const float clear_color[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_pSwapChain->Present(1, 0);
    }

    Dexter::Shutdown();

    if (g_overlayHwnd) { ::DestroyWindow(g_overlayHwnd); g_overlayHwnd = nullptr; }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(g_hwnd);
    ::UnregisterClassW(wc.lpszClassName, hInstance);
    ::UnregisterClassW(owc.lpszClassName, hInstance);
    return 0;
}