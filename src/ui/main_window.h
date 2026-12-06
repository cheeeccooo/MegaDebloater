#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <wil/com.h>

#include <functional>
#include <string>

namespace md::ui {

// Win32 window + Direct3D 11 swap chain + Dear ImGui backends.
//
// Idle policy (plan, 4): the window redraws only after an input or a redraw request,
// a few frames each time so ImGui can settle hover states and auto-sizing.
// With nothing happening the thread sleeps in WaitMessage() and uses no CPU.
class MainWindow {
public:
    using DrawFn = std::function<void()>;

    ~MainWindow();

    // Creates the window centred on the monitor under the mouse, at that monitor's DPI.
    bool create(HINSTANCE instance, DrawFn draw);
    // Message loop; returns the exit code.
    int run();

    // Thread-safe: asks the UI thread to redraw (for background work results, from M1 on).
    static void request_redraw();
    // The window, as owner of dialogs (folder picker). Null before create().
    static HWND handle();
    // Asked when the user closes the window: a non-empty text is shown and the window stays open
    // (e.g. while a cleanup is running).
    static void set_close_guard(std::function<std::wstring()> guard);
    // Called on the UI thread when the user comes back to the app (WM_ACTIVATEAPP) or the display
    // mode changes: things may have been changed meanwhile in other programs.
    static void set_activate_hook(std::function<void()> hook);

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

    bool create_device();
    void destroy_device();
    void create_render_target();
    void resize_buffers(UINT width, UINT height);
    void handle_device_lost();
    void render_frame();
    void set_dpi(UINT dpi);

    HWND hwnd_ = nullptr;
    DrawFn draw_;
    wil::com_ptr<ID3D11Device> device_;
    wil::com_ptr<ID3D11DeviceContext> context_;
    wil::com_ptr<IDXGISwapChain> swap_chain_;
    wil::com_ptr<ID3D11RenderTargetView> render_target_;

    bool imgui_ready_ = false;
    bool minimized_ = false;
    bool occluded_ = false;
    bool in_render_ = false;
    int frames_pending_ = 0;
    UINT dpi_ = 96;
};

} // namespace md::ui
