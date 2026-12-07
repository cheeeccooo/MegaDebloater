#include "ui/screenshot.h"

#include "platform/strings.h"
#include "ui/analysis_runner.h"
#include "ui/cleanup_runner.h"
#include "ui/fonts.h"
#include "ui/theme.h"

#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>

#include <wil/com.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <cmath>
#include <format>
#include <initializer_list>

#pragma comment(lib, "windowscodecs")

namespace md::ui {
namespace {

// Frames drawn per page before the capture: auto-sized cards need a couple to settle.
constexpr int kFramesPerPage = 4;

struct Target {
    wil::com_ptr<ID3D11Texture2D> texture;
    wil::com_ptr<ID3D11RenderTargetView> view;
    wil::com_ptr<ID3D11Texture2D> staging;
    UINT width = 0;
    UINT height = 0;
};

HRESULT create_target(ID3D11Device* device, UINT width, UINT height, Target& t)
{
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    HRESULT hr = device->CreateTexture2D(&desc, nullptr, t.texture.put());
    if (FAILED(hr))
        return hr;
    hr = device->CreateRenderTargetView(t.texture.get(), nullptr, t.view.put());
    if (FAILED(hr))
        return hr;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = device->CreateTexture2D(&desc, nullptr, t.staging.put());
    t.width = width;
    t.height = height;
    return hr;
}

HRESULT save_png(const std::filesystem::path& file, UINT width, UINT height, UINT stride, BYTE* pixels)
{
    wil::com_ptr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()));
    if (FAILED(hr))
        return hr;
    wil::com_ptr<IWICStream> stream;
    if (FAILED(hr = factory->CreateStream(stream.put())))
        return hr;
    if (FAILED(hr = stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)))
        return hr;
    wil::com_ptr<IWICBitmapEncoder> encoder;
    if (FAILED(hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())))
        return hr;
    if (FAILED(hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)))
        return hr;
    wil::com_ptr<IWICBitmapFrameEncode> frame;
    if (FAILED(hr = encoder->CreateNewFrame(frame.put(), nullptr)))
        return hr;
    if (FAILED(hr = frame->Initialize(nullptr)) || FAILED(hr = frame->SetSize(width, height)))
        return hr;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(hr = frame->SetPixelFormat(&format)))
        return hr;
    if (format != GUID_WICPixelFormat32bppBGRA)
        return E_UNEXPECTED;
    if (FAILED(hr = frame->WritePixels(height, stride, stride * height, pixels)))
        return hr;
    if (FAILED(hr = frame->Commit()))
        return hr;
    return encoder->Commit();
}

HRESULT capture(ID3D11DeviceContext* context, Target& t, const std::filesystem::path& file)
{
    context->CopyResource(t.staging.get(), t.texture.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = context->Map(t.staging.get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr))
        return hr;
    // Opaque image: force alpha to 255 so viewers do not show a checkerboard.
    auto* bytes = static_cast<BYTE*>(mapped.pData);
    for (UINT y = 0; y < t.height; ++y) {
        BYTE* row = bytes + static_cast<size_t>(y) * mapped.RowPitch;
        for (UINT x = 0; x < t.width; ++x)
            row[x * 4 + 3] = 255;
    }
    hr = save_png(file, t.width, t.height, mapped.RowPitch, bytes);
    context->Unmap(t.staging.get(), 0);
    return hr;
}

std::wstring hr_text(HRESULT hr) { return std::format(L"0x{:08X}", static_cast<unsigned>(hr)); }

} // namespace

ScreenshotResult save_screenshots(const std::filesystem::path& dir, const std::vector<int>& scales_percent,
                                  int logical_width, int logical_height, StartupInfo info, std::shared_ptr<const Analysis> analysis,
                                  std::shared_ptr<const CleanupScan> cleanup)
{
    ScreenshotResult result;

    wil::com_ptr<ID3D11Device> device;
    wil::com_ptr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = E_FAIL;
    for (const D3D_DRIVER_TYPE type : { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP }) {
        hr = D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
                               D3D11_SDK_VERSION, device.put(), nullptr, context.put());
        if (SUCCEEDED(hr))
            break;
    }
    if (FAILED(hr)) {
        result.error = L"Direct3D 11 non disponibile (" + hr_text(hr) + L").";
        return result;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendPlatformName = "md_offscreen";
    ImGui_ImplDX11_Init(device.get(), context.get());
    load_fonts();

    AnalysisRunner runner;
    runner.set_result(std::move(analysis));
    CleanupRunner cleanup_runner(CleanupPaths::from_system());
    cleanup_runner.set_scan(std::move(cleanup));
    AppShell shell(std::move(info), runner, cleanup_runner, CleanupPaths::from_system());
    shell.expand_examples();
    const ImVec4 bg = color::kBackground;
    const float clear[4] = { bg.x, bg.y, bg.z, 1.0f };

    for (const int percent : scales_percent) {
        const float scale = static_cast<float>(percent) / 100.0f;
        const auto width = static_cast<UINT>(std::lround(logical_width * scale));
        const auto height = static_cast<UINT>(std::lround(logical_height * scale));
        Target target;
        if (FAILED(hr = create_target(device.get(), width, height, target))) {
            result.error = std::format(L"Impossibile creare l'immagine {}x{} ({}).", width, height, hr_text(hr));
            break;
        }
        const std::filesystem::path folder = dir / std::to_wstring(percent);
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            result.error = L"Impossibile creare la cartella " + folder.wstring() + L".";
            break;
        }

        apply_theme(scale);
        for (int i = 0; i < kSectionCount && result.error.empty(); ++i) {
            const auto section = static_cast<Section>(i);
            shell.select(section);
            for (int frame = 0; frame < kFramesPerPage; ++frame) {
                io.DisplaySize = { static_cast<float>(width), static_cast<float>(height) };
                io.DeltaTime = 1.0f / 60.0f;
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); // no hover effects
                ImGui_ImplDX11_NewFrame();
                ImGui::NewFrame();
                shell.draw();
                ImGui::Render();
                ID3D11RenderTargetView* rtv = target.view.get();
                context->OMSetRenderTargets(1, &rtv, nullptr);
                context->ClearRenderTargetView(rtv, clear);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
            const std::filesystem::path file =
                folder / std::format(L"{:02}_{}.png", i + 1, to_wide(section_slug(section)));
            if (FAILED(hr = capture(context.get(), target, file))) {
                result.error = L"Impossibile salvare " + file.wstring() + L" (" + hr_text(hr) + L").";
                break;
            }
            result.files.push_back(file);
        }
        if (!result.error.empty())
            break;
    }

    ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    result.ok = result.error.empty();
    return result;
}

} // namespace md::ui
