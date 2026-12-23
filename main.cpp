// RbxSplit: Roblox server monitor and WireSock profile converter. A separate window; it never touches the game.
#include "app.h"
#include "gfx.h"
#include "ui.h"
#include <commdlg.h>
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, msg, w, l)) return 1;
    switch (msg) {
    case WM_SIZE: if (w != SIZE_MINIMIZED) { gfx::newW = LOWORD(l); gfx::newH = HIWORD(l); } return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

static HWND createWindow(HINSTANCE inst, float dpi) {
    const int w = (int)(ui::WIDTH * dpi), h = (int)(ui::HEIGHT * dpi);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc; wc.style = CS_CLASSDC; wc.lpfnWndProc = wndProc; wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); wc.lpszClassName = L"RbxSplit";
    RegisterClassExW(&wc);
    return CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"RbxSplit", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                           (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
}

static void setupImGui(HWND hwnd, float dpi) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigWindowsResizeFromEdges = false; // the top-left corner is fixed; resize with the bottom-right grip
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.SeparatorTextBorderSize = style.SeparatorSize; // the only change to the default style
    style.ScaleAllSizes(dpi);
    style.FontScaleDpi = dpi;
    io.Fonts->AddFontDefault();
    // Malgun Gothic only fills in what the default font lacks (Korean file names).
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    const fs::path font = fs::path(win) / "Fonts" / "malgun.ttf";
    if (fs::exists(font)) {
        ImFontConfig fc;
        fc.MergeMode = true;
        io.Fonts->AddFontFromFileTTF(utf8(font.wstring()).c_str(), 0.0f, &fc);
    }
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(gfx::dev, gfx::ctx);
}

static void chooseProfile(App& app, HWND hwnd) {
    wchar_t b[4096] = L"";
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o; o.hwndOwner = hwnd; o.lpstrFilter = L"WireGuard profile (*.conf)\0*.conf\0"; o.lpstrFile = b; o.nMaxFile = 4096;
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    std::lock_guard l(app.m);
    app.chooseProfile(b);
}
static void showInFolder(App& app, HWND hwnd) {
    std::wstring args;
    { std::lock_guard l(app.m); args = L"/select,\"" + app.output.wstring() + L"\""; }
    ShellExecuteW(hwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// UI check: --shot <file.bmp> [view] saves the window once everything is measured, then exits.
struct Shot {
    fs::path file; std::wstring view;
    ULONGLONG start = GetTickCount64();
    Shot() {
        int n = 0;
        LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
        if (a && n >= 3 && std::wstring(a[1]) == L"--shot") { file = a[2]; if (n > 3) view = a[3]; }
        LocalFree(a);
    }
    bool due(App& app) const {
        if (file.empty()) return false;
        const ULONGLONG t = GetTickCount64() - start;
        std::lock_guard l(app.m);
        return t > 40000 || (t > 1500 && app.measured());
    }
};

static int runLoop(App& app, HWND hwnd, float dpi, const Shot& shot) {
    for (int active = 3;; active--) {
        // Without input, draw only 4 times a second so the game keeps the GPU.
        if (active <= 0) MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        for (MSG msg; PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); active = 5) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (IsIconic(hwnd)) { active = 0; continue; }
        gfx::applyResize();
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        const ui::Result r = ui::draw(app, hwnd, dpi, shot.view);
        ImGui::Render();
        gfx::clear();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (shot.due(app)) return gfx::saveShot(shot.file) ? 0 : 2;
        if (FAILED(gfx::swap->Present(1, 0))) return 3;
        RECT c;
        GetClientRect(hwnd, &c);
        if ((int)r.size.x != c.right || (int)r.size.y != c.bottom) { // the OS window follows the ImGui window
            SetWindowPos(hwnd, nullptr, 0, 0, (int)r.size.x, (int)r.size.y, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            active = 4;
        }
        if (!r.open) return 0;
        if (r.choose) chooseProfile(app, hwnd);
        if (r.show) showInFolder(app, hwnd);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    const Shot shot;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    ImGui_ImplWin32_EnableDpiAwareness();
    const float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
    HWND hwnd = createWindow(inst, dpi);
    if (!hwnd || !gfx::init(hwnd)) { MessageBoxW(nullptr, L"Could not start Direct3D 11", L"RbxSplit", MB_ICONERROR); return 1; }
    ShowWindow(hwnd, shot.file.empty() ? SW_SHOWDEFAULT : SW_SHOWNOACTIVATE);
    setupImGui(hwnd, dpi);

    static App app;
    app.load();
    app.start();
    const int rc = runLoop(app, hwnd, dpi, shot);
    ShowWindow(hwnd, SW_HIDE); // a measurement in progress may take a moment to finish
    app.stop();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    gfx::shutdown();
    DestroyWindow(hwnd);
    WSACleanup();
    return rc;
}