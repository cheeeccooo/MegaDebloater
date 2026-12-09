#include "ui/screenshot.h"

#include "platform/strings.h"
#include "ui/analysis_runner.h"
#include "ui/cleanup_runner.h"
#include "ui/mail_runner.h"
#include "ui/monitor_runner.h"
#include "ui/tweak_runner.h"
#include "platform/startup.h"
#include "platform/system_ops.h"
#include "core/format.h"

#include <map>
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

// Fictitious boxes and senders (example.com) to show the Posta results without touching any real box.
MailState demo_mail_state()
{
    using namespace md::mail;
    MailState s;
    const int64_t now_ms = (fmt::now_utc_ticks() - 116444736000000000LL) / 10'000;
    const int64_t day = 86'400'000LL;
    struct Demo {
        const char* account;
        const char* from;
        int count, unread;
        uint64_t bytes;
        int days_ago;
        const char* labels;
        const char* unsub;
        const char* post;
    };
    const Demo demo[] = {
        { "casella1@example.com", "Negozio Esempio <offerte@negozio.example.com>", 214, 209, 31'000'000, 1, "CATEGORY_PROMOTIONS",
          "<https://negozio.example.com/u?id=1>, <mailto:esci@negozio.example.com>", "List-Unsubscribe=One-Click" },
        { "casella1@example.com", "Rete Sociale <notifiche@social.example.org>", 160, 151, 12'000'000, 0, "CATEGORY_SOCIAL",
          "<https://social.example.org/unsub>", "" },
        { "casella1@example.com", "Banca Esempio <avvisi@banca.example.net>", 96, 3, 4'000'000, 2, "CATEGORY_UPDATES", "", "" },
        { "casella1@example.com", "Notizie del Giorno <newsletter@notizie.example.com>", 330, 322, 58'000'000, 0, "CATEGORY_UPDATES",
          "<https://notizie.example.com/stop>", "List-Unsubscribe=One-Click" },
        { "casella1@example.com", "Mario Rossi <mario.rossi@example.com>", 41, 0, 9'000'000, 5, "", "", "" },
        { "casella2@example.com", "Viaggi Esempio <promo@viaggi.example.com>", 120, 120, 22'000'000, 3, "CATEGORY_PROMOTIONS",
          "<mailto:unsubscribe@viaggi.example.com>", "" },
        { "casella2@example.com", "Corso Online <info@corso.example.org>", 58, 40, 6'500'000, 12, "CATEGORY_PROMOTIONS",
          "<https://corso.example.org/esci>", "List-Unsubscribe=One-Click" },
        { "casella2@example.com", "Associazione Esempio <segreteria@associazione.example.org>", 22, 2, 3'000'000, 20, "", "", "" },
    };
    std::map<std::string, std::vector<MessageMeta>> by_account;
    int n = 0;
    for (const Demo& d : demo) {
        for (int i = 0; i < d.count; ++i) {
            MessageMeta m;
            m.id = std::to_string(++n);
            m.from = d.from;
            m.internal_ms = now_ms - (d.days_ago + i) * day / 2;
            m.size = d.bytes / static_cast<uint64_t>(d.count);
            m.subject = i == 0 ? "Le novità di questa settimana" : "Messaggio";
            if (*d.labels)
                m.labels.push_back(d.labels);
            if (i < d.unread)
                m.labels.push_back("UNREAD");
            m.list_unsubscribe = d.unsub;
            m.list_unsubscribe_post = d.post;
            by_account[d.account].push_back(std::move(m));
        }
    }
    for (auto& [account, messages] : by_account) {
        Account a;
        a.email = account;
        a.connected_at = fmt::now_utc_ticks() - 3LL * 86'400 * 10'000'000;
        s.accounts.push_back(a);
        s.analyses[account] = std::make_shared<AccountAnalysis>(summarize(account, 12, messages));
    }
    s.done[{ "casella1@example.com", "newsletter@notizie.example.com" }].unsubscribed = true;
    return s;
}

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
    MailRunner mail_runner(info.data_dir);  // empty: the first Posta capture shows the guide
    TweakRunner tweak_runner(info.data_dir / L"ripristino");  // nothing is applied here: no file is written
    ProgramsRunner programs_runner(info.data_dir / L"ripristino");
    {
        // The real list, read here (read-only).
        ProgramList list = read_installed_programs(true);
        auto state = std::make_shared<ProgramsState>();
        state->programs = std::move(list.programs);
        state->error = std::move(list.error);
        state->read_at = fmt::now_utc_ticks();
        state->sizes_done = true;
        programs_runner.set_state(std::move(state));
    }
    SpaceRunner space_runner;
    {
        // The real tree of the system drive, read here (read-only).
        wchar_t windir[MAX_PATH] = {};
        GetWindowsDirectoryW(windir, MAX_PATH);
        auto r = std::make_shared<SpaceResult>();
        r->drive = std::wstring(windir, 2);
        r->scan = scan_space(r->drive + L"\\", nullptr, [](uint64_t, uint64_t) {});
        r->scanned_at = fmt::now_utc_ticks();
        space_runner.set_result(std::move(r));
    }
    const std::filesystem::path info_data_dir = info.data_dir;
    AppShell shell(std::move(info), runner, cleanup_runner, CleanupPaths::from_system(), mail_runner, tweak_runner, programs_runner, space_runner);
    {
        // The real state of the catalog, read here (read-only), so the captures show it.
        SystemBackend backend;
        auto states = std::make_shared<TweakStates>();
        for (const auto& item : shell.tweak_items_all())
            states->items[item.id] = tweaks::read_state(backend, item.steps);
        states->startup = read_startup_entries();
        states->read_at = fmt::now_utc_ticks();
        tweak_runner.set_states(std::move(states));
    }
    // The real processes, read here twice (read-only; no history is written).
    MonitorRunner monitor_runner(info_data_dir, false);
    monitor_runner.sample_now();
    shell.set_monitor(&monitor_runner);
    if (const auto ms = monitor_runner.state())
        for (const auto& g : ms->groups)
            if (g.kind == monitor::Kind::Bloat) {
                shell.expand("mon:" + to_utf8(g.key));
                break;
            }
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
        mail_runner.set_state({});
        // Every page, then the Posta again with fictitious results.
        shell.set_debloat_tab(0);
        for (int i = 0; i <= kSectionCount + 5 && result.error.empty(); ++i) {
            const bool mail_demo = i == kSectionCount;
            const bool dialog = i == kSectionCount + 2;
            const bool outside = i == kSectionCount + 3;  // values changed outside the app: switches locked
            const bool apps = i == kSectionCount + 4;     // the preinstalled apps
            const bool bloat = i == kSectionCount + 5;    // Monitor › «Cosa mi sta bloatando»
            const bool catalog = i == kSectionCount + 1 || dialog || outside || apps;
            const auto section = mail_demo ? Section::Mail : catalog ? Section::Debloat : bloat ? Section::Monitor : static_cast<Section>(i);
            shell.set_monitor_tab(bloat ? 1 : 0);
            if (mail_demo) {
                mail_runner.set_state(demo_mail_state());
                shell.expand("mail:casella1@example.com|offerte@negozio.example.com");
            }
            if (catalog) {
                shell.set_debloat_tab(1);
                shell.expand("tw:start:start.recommendations");
            }
            if (dialog)
                shell.show_tweak_preview_example();
            if (apps) {
                shell.set_debloat_tab(2);
                shell.expand("tw:apps.bloat:app.weather");
            }
            if (outside) {
                shell.set_debloat_tab(4);
                shell.expand("tw:telemetry:telemetry.minimum");
                tweak_runner.set_outside_changes({ L"Telemetria al minimo consentito", L"Avvio: Microsoft Edge" });
            }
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
                folder / std::format(L"{:02}_{}{}.png", i + 1, to_wide(section_slug(section)), mail_demo ? L"-esempio" : dialog ? L"-conferma" : outside ? L"-cambiato-fuori" : apps ? L"-app" : catalog ? L"-catalogo" : bloat ? L"-bloat" : L"");
            if (FAILED(hr = capture(context.get(), target, file))) {
                result.error = L"Impossibile salvare " + file.wstring() + L" (" + hr_text(hr) + L").";
                break;
            }
            result.files.push_back(file);
            if (dialog)
                shell.close_tweak_dialog();
            if (outside)
                tweak_runner.set_outside_changes({});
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
