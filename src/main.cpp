// MegaDebloater entry point: command line, elevation, data folder, log, main window.

#include "app/version.h"
#include "core/cleanup.h"
#include "core/cmdline.h"
#include "core/collect.h"
#include "core/data_dir.h"
#include "core/log.h"
#include "core/reference.h"
#include "core/report.h"
#include "core/settings.h"
#include "platform/proc_list.h"
#include "platform/console.h"
#include "platform/elevation.h"
#include "platform/programs.h"
#include "platform/strings.h"
#include "platform/startup.h"
#include "platform/system_ops.h"
#include "core/tweaks/catalog.h"
#include "platform/system.h"
#include "platform/wmi.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/cleanup_runner.h"
#include "ui/mail_runner.h"
#include "ui/monitor_runner.h"
#include "ui/tweak_runner.h"
#include "ui/main_window.h"
#include "ui/screenshot.h"

#include <windows.h>
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>

#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {

using namespace md;

constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;

void message_box(const std::wstring& text, UINT icon)
{
    MessageBoxW(nullptr, text.c_str(), kAppName, MB_OK | icon | MB_SETFOREGROUND);
}

std::vector<std::wstring> arguments()
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args;
    for (int i = 1; argv && i < argc; ++i)
        args.emplace_back(argv[i]);
    if (argv)
        LocalFree(argv);
    return args;
}

// Facts shown in Settings. Read-only: usable by the GUI and by --screenshot.
ui::StartupInfo startup_info(bool elevated, const std::filesystem::path& data_dir, const std::filesystem::path& log_file)
{
    ui::StartupInfo info;
    info.version = kAppVersion;
    info.windows = read_windows_version().to_string();
    info.data_dir = data_dir;
    info.log_file = log_file;
    info.elevated = elevated;
    info.account = compare_with_session_user();
    return info;
}

int run_screenshots(const CommandLine& cl)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (SUCCEEDED(com))
        init_com_security();
    // The real (read-only) analysis, so the pages show real data. Nothing is created next to the exe:
    // the data folder is only shown, as it would be.
    auto analysis = ui::run_analysis_now();
    Settings settings;
    load_settings(executable_directory() / kDataDirName / kSettingsFileName, settings);
    auto cleanup = std::make_shared<const CleanupScan>(scan_cleanup(CleanupPaths::from_system(), settings.excluded_paths));
    const ui::ScreenshotResult r = ui::save_screenshots(cl.screenshot_dir, cl.scales, cl.width, cl.height,
                                                        startup_info(is_process_elevated(), executable_directory() / kDataDirName, {}),
                                                        std::move(analysis), std::move(cleanup));
    if (SUCCEEDED(com))
        CoUninitialize();
    for (const auto& file : r.files)
        console::out(file.wstring() + L"\n");
    if (!r.ok) {
        console::err(r.error + L"\n");
        return kExitFailure;
    }
    return kExitOk;
}

// --report: read-only (plan, 7.8). Nothing is written except the --out file the user asked for:
// no data folder, no log, no reference.
int run_report(const CommandLine& cl, const std::function<void(const std::wstring&, bool)>& print)
{
    if (!cl.section.empty() && !is_report_section(cl.section)) {
        print(std::format(L"Sezione sconosciuta: {}. Sezioni disponibili: {}.\n", cl.section, report_sections_list()), true);
        return kExitUsage;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(com))
        init_com_security();

    CollectOptions options;
    options.measure_space = cl.section.empty() || cl.section == L"spazio";
    Settings marks_from;
    load_settings(executable_directory() / kDataDirName / kSettingsFileName, marks_from);
    Analysis analysis = analyze(collect_snapshot(options), marks_from.health_resolved);

    const std::filesystem::path data = executable_directory() / kDataDirName;
    ReportInput input{ analysis, std::nullopt, {} };
    input.reference = load_reference(data / kReferenceFileName, &input.reference_error);
    if (cl.section.empty() || cl.section == L"pulizia") {
        // Only sizes are calculated: nothing is deleted (plan, 7.8).
        Settings settings;
        if (load_settings(data / kSettingsFileName, settings, &input.settings_error) != SettingsLoad::Invalid)
            input.settings_error.clear();
        input.excluded_paths = settings.excluded_paths;
        input.cleanup = scan_cleanup(CleanupPaths::from_system(), settings.excluded_paths);
    }
    if (cl.section.empty() || cl.section == L"catalogo") {
        // Reading only: registry, service configuration, hibernation state, DISM /Get-ReservedStorageState.
        if (const auto catalog = tweaks::load_catalog(&input.catalog_error)) {
            SystemBackend backend;
            std::vector<CatalogReportRow> rows;
            for (const auto& it : catalog->items) {
                if (!it.valid_for(analysis.snapshot.windows.version.build))
                    continue;
                const auto st = tweaks::read_state(backend, it.steps);
                const tweaks::Group* g = catalog->group(it.group);
                rows.push_back({ it.id, g ? g->title : it.group, it.title, it.impact, it.suggested, it.advanced, st.readable, st.active, st.partial, st.error });
            }
            input.catalog = std::move(rows);
        }
    }
    if (cl.section.empty() || cl.section == L"avvio")
        input.startup = read_startup_entries();  // read-only: Run keys, Startup folders, StartupApproved
    if (cl.section.empty() || cl.section == L"programmi") {
        // Read-only: Uninstall keys and the user's packages; folder sizes are measured.
        ProgramList list = read_installed_programs(true);
        input.programs = std::move(list.programs);
        input.programs_error = std::move(list.error);
    }

    if (cl.section.empty() || cl.section == L"monitor") {
        // Read-only: the processes, their services, tasks and startup entries.
        MonitorReport m = read_monitor_report();
        if (m.error.empty()) {
            input.monitor_markdown = std::move(m.markdown);
            input.monitor_json = std::move(m.json);
        } else {
            input.monitor_error = std::move(m.error);
        }
    }

    const std::string text = cl.format == ReportFormat::Json ? report_json(input, cl.section) : report_markdown(input, cl.section);

    wmi_release_thread_cache();
    if (SUCCEEDED(com))
        CoUninitialize();

    if (!cl.out_path.empty()) {
        std::ofstream out(std::filesystem::path(cl.out_path), std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            print(L"Non riesco a scrivere il rapporto in " + cl.out_path + L"\n", true);
            return kExitFailure;
        }
        print(L"Rapporto scritto in " + cl.out_path + L"\n", false);
        return kExitOk;
    }
    print(to_wide(text), false);
    return kExitOk;
}

// Command-line modes: never elevated, never a window (plan, 6.2).
int run_command_line(const CommandLine& cl)
{
    const bool has_console = console::init();
    auto print = [&](const std::wstring& text, bool error, UINT icon) {
        const bool written = error ? console::err(text) : console::out(text);
        if (!written && !has_console)
            message_box(text, icon); // started from Explorer: no console to write to
    };

    switch (cl.mode) {
    case LaunchMode::Version:
        print(std::format(L"{} {}\n", kAppName, kAppVersion), false, MB_ICONINFORMATION);
        return kExitOk;
    case LaunchMode::Help:
        print(usage_text(), false, MB_ICONINFORMATION);
        return kExitOk;
    case LaunchMode::Screenshot:
        return run_screenshots(cl);
    case LaunchMode::Report:
        return run_report(cl, [&](const std::wstring& text, bool error) {
            print(text, error, error ? MB_ICONWARNING : MB_ICONINFORMATION);
        });
    case LaunchMode::Invalid:
    default:
        print(cl.error + L"\n\n" + usage_text(), true, MB_ICONWARNING);
        return kExitUsage;
    }
}

// Returns true if this process should go on with the GUI; otherwise sets exit_code.
bool ensure_elevated(const CommandLine& cl, int& exit_code)
{
    if (is_process_elevated())
        return true;

    if (cl.relaunched_elevated) {
        // We asked for elevation and still do not have it (e.g. UAC turned off for a standard user).
        message_box(L"MegaDebloater non ha ottenuto i diritti di amministratore, che servono per leggere "
                    L"e configurare il sistema.\n\nChiedi a chi gestisce il PC un account amministratore "
                    L"e riapri l'app.",
                    MB_ICONERROR);
        exit_code = kExitFailure;
        return false;
    }

    const RelaunchOutcome outcome = relaunch_elevated(executable_path(), kElevatedFlag);
    switch (outcome.result) {
    case RelaunchResult::Started:
        exit_code = kExitOk;
        break;
    case RelaunchResult::Cancelled:
        message_box(L"MegaDebloater ha bisogno dei diritti di amministratore per leggere e configurare il sistema.\n\n"
                    L"Hai risposto No alla richiesta di Windows, quindi l'app si chiude. Riaprila quando vuoi.",
                    MB_ICONINFORMATION);
        exit_code = kExitFailure;
        break;
    case RelaunchResult::Failed:
        message_box(L"Non è stato possibile chiedere i diritti di amministratore:\n" +
                        win32_error_text(outcome.win32_error),
                    MB_ICONERROR);
        exit_code = kExitFailure;
        break;
    }
    return false;
}

// A named mutex that lives as long as the app: the Setup (installer/MegaDebloater.iss, AppMutex) sees it and does not
// update or uninstall while the app is open. The app is elevated and the Setup is not, so everyone may open the mutex.
void create_open_marker()
{
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, FALSE };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;BA)(A;;GA;;;SY)(A;;0x100000;;;WD)S:(ML;;NW;;;LW)",
                                                              SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        return;
    CreateMutexW(&sa, FALSE, L"MegaDebloater-aperto"); // closed by the system when the process ends
    LocalFree(sa.lpSecurityDescriptor);
}

std::wstring data_dir_error(const DataDir& data)
{
    const std::wstring what = data.status == DataDirStatus::CannotCreate ? L"non riesce a crearla"
                                                                         : L"non riesce a scriverci";
    return std::format(L"MegaDebloater tiene tutti i suoi dati nella cartella\n\n{}\n\naccanto al programma, ma {}:\n{}\n\n"
                       L"Sposta MegaDebloater.exe in una cartella dove si può scrivere (ad esempio Documenti "
                       L"o una chiavetta non protetta) e riaprilo.",
                       data.root.wstring(), what, win32_error_text(data.win32_error));
}

int run_gui(const CommandLine& cl, HINSTANCE instance)
{
    int exit_code = kExitOk;
    if (!ensure_elevated(cl, exit_code))
        return exit_code;

    create_open_marker();
    const DataDir data = prepare_data_dir(executable_directory());
    if (!data.ok()) {
        message_box(data_dir_error(data), MB_ICONERROR);
        return kExitFailure;
    }
    log::open(data.logs);

    ui::StartupInfo info = startup_info(true, data.root, log::current_file());

    log::info(std::format(L"Avvio di {} {} ({})", kAppName, kAppVersion, executable_path().wstring()));
    log::info(info.windows);
    log::info(std::format(L"Account dell'app: {}; account collegato: {}", info.account.process_user,
                          info.account.session_user));
    if (info.account.known && !info.account.same_user)
        log::warning(L"L'app gira con un account diverso da quello collegato: le impostazioni personali riguardano "
                     L"l'account dell'app");

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (SUCCEEDED(com))
        init_com_security();

    int result = kExitFailure;
    {
        const CleanupPaths cleanup_paths = CleanupPaths::from_system();
        ui::AnalysisRunner analysis; // the runners outlive the shell, which draws their results
        ui::CleanupRunner cleanup(cleanup_paths);
        ui::MailRunner mail(data.root); // reads the encrypted files only: no network until a click
        mail.reload();
        ui::TweakRunner tweaks(data.root / L"ripristino");
        ui::ProgramsRunner programs(data.root / L"ripristino");
        ui::SpaceRunner space;
        ui::MonitorRunner monitor(data.root, true);
        ui::AppShell shell(std::move(info), analysis, cleanup, cleanup_paths, mail, tweaks, programs, space);
        shell.set_monitor(&monitor);
        ui::MainWindow window;
        if (window.create(instance, [&shell] { shell.draw(); })) {
            // Read-only: the first thing the user sees is the state of the PC and what can be removed.
            analysis.start();
            cleanup.start_scan(shell.excluded_paths());
            programs.start_read();
            // Read-only: the processes, every 10 seconds (every 2 while the Monitor is on screen).
            monitor.start();
            // Changes made outside the app block the switches until the user reloads.
            tweaks.start_watching();
            ui::MainWindow::set_activate_hook([&tweaks] { tweaks.request_check(); });
            ui::MainWindow::set_close_guard([&cleanup, &programs]() -> std::wstring {
                if (programs.uninstalling())
                    return L"C'è una disinstallazione in corso. Aspetta che finisca e poi chiudi l'app.";
                if (programs.upgrading())
                    return L"C'è un aggiornamento in corso. Aspetta che finisca e poi chiudi l'app.";
                if (!cleanup.cleaning())
                    return {};
                return L"C'è una pulizia in corso. Aspetta che finisca (o premi «Interrompi» nella pagina Pulizia) "
                       L"e poi chiudi l'app.";
            });
            result = window.run();
            ui::MainWindow::set_close_guard({});
            ui::MainWindow::set_activate_hook({});
            mail.cancel(); // an operation on the mail stops at the next request
        } else {
            message_box(L"Non è stato possibile aprire la finestra di MegaDebloater.\n\nI dettagli sono nel log in:\n" +
                            data.logs.wstring(),
                        MB_ICONERROR);
        }
    }

    if (SUCCEEDED(com))
        CoUninitialize();
    log::info(std::format(L"Chiusura (codice {})", result));
    log::close();
    return result;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    const std::vector<std::wstring> args = arguments();
    const CommandLine cl = parse_command_line(args);
    if (cl.mode != LaunchMode::Gui)
        return run_command_line(cl);
    return run_gui(cl, instance);
}
