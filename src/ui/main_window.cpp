#include "ui/main_window.h"

#include "core/log.h"
#include "ui/fonts.h"
#include "ui/theme.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellscalingapi.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <format>

#pragma comment(lib, "comctl32")
#pragma comment(lib, "shcore")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace md::ui {
namespace {

constexpr wchar_t kClassName[] = L"MegaDebloaterWindow";
constexpr UINT kRedrawMessage = WM_APP + 1;
constexpr int kFramesAfterEvent = 4;

// Logical (96 DPI) window sizes.
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 840;
constexpr int kMinWidth = 960;
constexpr int kMinHeight = 620;

HWND g_hwnd = nullptr;
std::function<std::wstring()> g_close_guard;
std::function<void()> g_activate_hook;

int scaled(int logical, UINT dpi) { return MulDiv(logical, static_cast<int>(dpi), 96); }

void apply_dark_title_bar(HWND hwnd)
{
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    // Windows 11 only (ignored elsewhere): caption the same color as the app background.
    const COLORREF caption = RGB(20, 20, 22);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
}

HICON load_icon(HINSTANCE instance, int metric_x, int metric_y, UINT dpi)
{
    HICON icon = nullptr;
    LoadIconWithScaleDown(instance, MAKEINTRESOURCEW(1), GetSystemMetricsForDpi(metric_x, dpi),
                          GetSystemMetricsForDpi(metric_y, dpi), &icon);
    return icon;
}

} // namespace

MainWindow::~MainWindow()
{
    if (imgui_ready_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    destroy_device();
    if (hwnd_)
        DestroyWindow(hwnd_);
    g_hwnd = nullptr;
}

HWND MainWindow::handle()
{
    return g_hwnd;
}

void MainWindow::set_close_guard(std::function<std::wstring()> guard)
{
    g_close_guard = std::move(guard);
}

void MainWindow::set_activate_hook(std::function<void()> hook)
{
    g_activate_hook = std::move(hook);
}

void MainWindow::request_redraw()
{
    if (g_hwnd)
        PostMessageW(g_hwnd, kRedrawMessage, 0, 0);
}

bool MainWindow::create(HINSTANCE instance, DrawFn draw)
{
    draw_ = std::move(draw);

    // Monitor under the mouse: open where the user is looking.
    POINT cursor{};
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(monitor, &mi);
    UINT dpi_x = 96, dpi_y = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)))
        dpi_x = 96;
    dpi_ = dpi_x;

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(20, 20, 22)); // no white flash before the first frame
    wc.lpszClassName = kClassName;
    wc.hIcon = load_icon(instance, SM_CXICON, SM_CYICON, dpi_);
    wc.hIconSm = load_icon(instance, SM_CXSMICON, SM_CYSMICON, dpi_);
    if (!RegisterClassExW(&wc)) {
        log::error(std::format(L"RegisterClassEx non riuscita: {}", GetLastError()));
        return false;
    }

    // Client size at the monitor's DPI, clamped to the work area, centred.
    const DWORD style = WS_OVERLAPPEDWINDOW;
    const RECT& work = mi.rcWork;
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    RECT rect{ 0, 0, scaled(kDefaultWidth, dpi_), scaled(kDefaultHeight, dpi_) };
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, dpi_);
    const int width = std::min<int>(rect.right - rect.left, work_w * 92 / 100);
    const int height = std::min<int>(rect.bottom - rect.top, work_h * 92 / 100);
    const int x = work.left + (work_w - width) / 2;
    const int y = work.top + (work_h - height) / 2;

    hwnd_ = CreateWindowExW(0, kClassName, L"MegaDebloater", style, x, y, width, height, nullptr, nullptr,
                            instance, this);
    if (!hwnd_) {
        log::error(std::format(L"CreateWindowEx non riuscita: {}", GetLastError()));
        return false;
    }
    g_hwnd = hwnd_;
    dpi_ = GetDpiForWindow(hwnd_);
    apply_dark_title_bar(hwnd_);

    if (!create_device())
        return false;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // portable: nothing written next to the exe or elsewhere
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(device_.get(), context_.get());
    const Fonts& f = load_fonts();
    log::info(std::format(L"Font: testo {}, titoli {}, icone {}", f.body_file, f.semibold_file, f.icon_file));
    set_dpi(dpi_);
    imgui_ready_ = true;

    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    frames_pending_ = kFramesAfterEvent;
    return true;
}

int MainWindow::run()
{
    for (;;) {
        // Sleep until something happens: this is what keeps the CPU at zero when idle.
        if (frames_pending_ <= 0 || minimized_ || occluded_)
            WaitMessage();

        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                return static_cast<int>(msg.wParam);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            frames_pending_ = kFramesAfterEvent;
        }

        if (minimized_)
            continue;
        if (occluded_) {
            if (swap_chain_->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED)
                continue;
            occluded_ = false;
        }
        if (frames_pending_ > 0) {
            render_frame();
            --frames_pending_;
        }
    }
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->imgui_ready_ && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam))
        return TRUE;
    if (msg == WM_NCDESTROY && self) {
        self->hwnd_ = nullptr;
        g_hwnd = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (self && self->hwnd_ == hwnd)
        return self->handle_message(msg, wparam, lparam);
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg) {
    case WM_SIZE:
        minimized_ = wparam == SIZE_MINIMIZED;
        if (!minimized_ && swap_chain_) {
            resize_buffers(LOWORD(lparam), HIWORD(lparam));
            // Draw now: during a drag-resize Windows runs its own message loop and ours is paused.
            render_frame();
        }
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        EndPaint(hwnd_, &ps);
        frames_pending_ = kFramesAfterEvent;
        return 0;
    }

    case WM_ERASEBKGND:
        return swap_chain_ ? 1 : DefWindowProcW(hwnd_, msg, wparam, lparam);

    case WM_DPICHANGED: {
        set_dpi(HIWORD(wparam));
        const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
        RECT rect{ 0, 0, scaled(kMinWidth, dpi_), scaled(kMinHeight, dpi_) };
        AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi_);
        mmi->ptMinTrackSize = { rect.right - rect.left, rect.bottom - rect.top };
        return 0;
    }

    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) == SC_KEYMENU) // no beep / menu on Alt
            return 0;
        break;

    case WM_ACTIVATEAPP:
        if (wparam && g_activate_hook)
            g_activate_hook();
        break;

    case WM_DISPLAYCHANGE:
        if (g_activate_hook)
            g_activate_hook();
        break;

    case kRedrawMessage:
        frames_pending_ = kFramesAfterEvent;
        return 0;

    case WM_CLOSE:
        if (g_close_guard) {
            const std::wstring reason = g_close_guard();
            if (!reason.empty()) {
                MessageBoxW(hwnd_, reason.c_str(), L"MegaDebloater", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
        }
        break;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

bool MainWindow::create_device()
{
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL obtained{};
    // Hardware first; WARP (software) for remote desktops, VMs or broken drivers.
    for (const D3D_DRIVER_TYPE type : { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP }) {
        const HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, levels, ARRAYSIZE(levels),
                                                         D3D11_SDK_VERSION, &sd, swap_chain_.put(), device_.put(),
                                                         &obtained, context_.put());
        if (SUCCEEDED(hr)) {
            log::info(std::format(L"Direct3D 11 pronto ({}, livello {:x})",
                                  type == D3D_DRIVER_TYPE_HARDWARE ? L"scheda video" : L"WARP software",
                                  static_cast<unsigned>(obtained)));
            // Alt+Enter fullscreen is not wanted.
            wil::com_ptr<IDXGIFactory> factory;
            if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(factory.put()))))
                factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
            create_render_target();
            return true;
        }
        log::warning(std::format(L"D3D11CreateDeviceAndSwapChain non riuscita (0x{:08X})", static_cast<unsigned>(hr)));
        destroy_device();
    }
    return false;
}

void MainWindow::destroy_device()
{
    render_target_.reset();
    swap_chain_.reset();
    context_.reset();
    device_.reset();
}

void MainWindow::create_render_target()
{
    wil::com_ptr<ID3D11Texture2D> back_buffer;
    if (SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(back_buffer.put()))))
        device_->CreateRenderTargetView(back_buffer.get(), nullptr, render_target_.put());
}

void MainWindow::resize_buffers(UINT width, UINT height)
{
    if (width == 0 || height == 0)
        return;
    render_target_.reset();
    if (FAILED(swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
        handle_device_lost();
        return;
    }
    create_render_target();
}

void MainWindow::handle_device_lost()
{
    // Driver update or GPU reset: rebuild the device and the ImGui renderer.
    log::warning(L"Dispositivo Direct3D perso: lo ricreo");
    if (imgui_ready_)
        ImGui_ImplDX11_Shutdown();
    destroy_device();
    if (create_device() && imgui_ready_)
        ImGui_ImplDX11_Init(device_.get(), context_.get());
}

void MainWindow::set_dpi(UINT dpi)
{
    dpi_ = dpi ? dpi : 96;
    apply_theme(static_cast<float>(dpi_) / 96.0f);
    log::info(std::format(L"Scala dello schermo: {}% ({} DPI)", dpi_ * 100 / 96, dpi_));
}

void MainWindow::render_frame()
{
    if (!imgui_ready_ || !render_target_ || in_render_)
        return;
    in_render_ = true;

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    if (draw_)
        draw_();
    ImGui::Render();

    const ImVec4 bg = color::kBackground;
    const float clear[4] = { bg.x, bg.y, bg.z, 1.0f };
    ID3D11RenderTargetView* rtv = render_target_.get();
    context_->OMSetRenderTargets(1, &rtv, nullptr);
    context_->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    const HRESULT hr = swap_chain_->Present(1, 0); // vsync
    in_render_ = false;
    if (hr == DXGI_STATUS_OCCLUDED)
        occluded_ = true;
    else if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        handle_device_lost();
}

} // namespace md::ui
