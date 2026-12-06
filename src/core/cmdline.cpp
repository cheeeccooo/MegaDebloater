#include "core/cmdline.h"

#include <algorithm>

namespace md {
namespace {

CommandLine invalid(std::wstring message)
{
    CommandLine cl;
    cl.mode = LaunchMode::Invalid;
    cl.error = std::move(message);
    return cl;
}

// "100,150,200" -> {100, 150, 200}; every value in [50, 400], no duplicates kept.
bool parse_scales(const std::wstring& text, std::vector<int>& out)
{
    out.clear();
    size_t start = 0;
    while (start <= text.size()) {
        const size_t comma = text.find(L',', start);
        const std::wstring part = text.substr(start, comma == std::wstring::npos ? std::wstring::npos : comma - start);
        if (part.empty() || part.size() > 3 || part.find_first_not_of(L"0123456789") != std::wstring::npos)
            return false;
        const int value = std::stoi(part);
        if (value < 50 || value > 400)
            return false;
        if (std::find(out.begin(), out.end(), value) == out.end())
            out.push_back(value);
        if (comma == std::wstring::npos)
            break;
        start = comma + 1;
    }
    return !out.empty();
}

// "3440x1440" -> 3440, 1440; width 640..7680, height 480..4320.
bool parse_size(const std::wstring& text, int& width, int& height)
{
    const size_t x = text.find_first_of(L"xX");
    if (x == std::wstring::npos)
        return false;
    const std::wstring w = text.substr(0, x);
    const std::wstring h = text.substr(x + 1);
    for (const auto& part : { w, h })
        if (part.empty() || part.size() > 4 || part.find_first_not_of(L"0123456789") != std::wstring::npos)
            return false;
    width = std::stoi(w);
    height = std::stoi(h);
    return width >= 640 && width <= 7680 && height >= 480 && height <= 4320;
}

} // namespace

CommandLine parse_command_line(std::span<const std::wstring> args)
{
    CommandLine cl;
    bool report = false;
    bool version = false;
    bool help = false;
    bool screenshot = false;
    bool report_option_seen = false;
    bool screenshot_option_seen = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& arg = args[i];
        auto next_value = [&](std::wstring& target) -> bool {
            if (i + 1 >= args.size() || args[i + 1].empty() || args[i + 1].starts_with(L"--"))
                return false;
            target = args[++i];
            return true;
        };

        if (arg == L"--report") {
            report = true;
        } else if (arg == L"--version") {
            version = true;
        } else if (arg == L"--help" || arg == L"-h" || arg == L"/?") {
            help = true;
        } else if (arg == kElevatedFlag) {
            cl.relaunched_elevated = true;
        } else if (arg == L"--screenshot") {
            screenshot = true;
            if (!next_value(cl.screenshot_dir))
                return invalid(L"Manca la cartella dopo --screenshot.");
        } else if (arg == L"--scale") {
            screenshot_option_seen = true;
            std::wstring value;
            if (!next_value(value))
                return invalid(L"Manca l'elenco delle scale dopo --scale (ad esempio 100,150,200).");
            if (!parse_scales(value, cl.scales))
                return invalid(L"Scale non valide: " + value + L". Usa percentuali tra 50 e 400 separate da virgole.");
        } else if (arg == L"--size") {
            screenshot_option_seen = true;
            std::wstring value;
            if (!next_value(value) || !parse_size(value, cl.width, cl.height))
                return invalid(L"Dimensione non valida dopo --size. Usa LARGHEZZAxALTEZZA, ad esempio 3440x1440.");
        } else if (arg == L"--section") {
            report_option_seen = true;
            if (!next_value(cl.section))
                return invalid(L"Manca il nome della sezione dopo --section.");
        } else if (arg == L"--out") {
            report_option_seen = true;
            if (!next_value(cl.out_path))
                return invalid(L"Manca il percorso del file dopo --out.");
        } else if (arg == L"--format") {
            report_option_seen = true;
            std::wstring value;
            if (!next_value(value))
                return invalid(L"Manca il formato dopo --format (md oppure json).");
            if (value == L"md")
                cl.format = ReportFormat::Markdown;
            else if (value == L"json")
                cl.format = ReportFormat::Json;
            else
                return invalid(L"Formato sconosciuto: " + value + L". Usa md oppure json.");
        } else {
            return invalid(L"Opzione sconosciuta: " + arg);
        }
    }

    const int modes = int(report) + int(version) + int(help) + int(screenshot);
    if (modes > 1)
        return invalid(L"Usa una sola tra --report, --screenshot, --version e --help.");
    if (report_option_seen && !report)
        return invalid(L"--section, --format e --out valgono solo insieme a --report.");
    if (screenshot_option_seen && !screenshot)
        return invalid(L"--scale e --size valgono solo insieme a --screenshot.");
    if (screenshot && cl.scales.empty())
        cl.scales = { 100, 150, 200 };
    if (cl.relaunched_elevated && modes > 0)
        return invalid(L"--elevated è riservato all'app e non si usa con altre opzioni.");

    if (help)
        cl.mode = LaunchMode::Help;
    else if (version)
        cl.mode = LaunchMode::Version;
    else if (report)
        cl.mode = LaunchMode::Report;
    else if (screenshot)
        cl.mode = LaunchMode::Screenshot;
    else
        cl.mode = LaunchMode::Gui;
    return cl;
}

std::wstring usage_text()
{
    return L"Uso:\n"
           L"  MegaDebloater.exe                  apre l'app (chiede i diritti di amministratore)\n"
           L"  MegaDebloater.exe --report [--section <nome>] [--format md|json] [--out <file>]\n"
           L"                                     rapporto in sola lettura, senza finestre né UAC\n"
           L"  MegaDebloater.exe --screenshot <cartella> [--scale 100,150,200] [--size 1280x840]\n"
           L"                                     salva un'immagine di ogni pagina (per lo sviluppo),\n"
           L"                                     senza finestre né UAC\n"
           L"  MegaDebloater.exe --version        mostra la versione\n"
           L"  MegaDebloater.exe --help           mostra questo aiuto\n";
}

} // namespace md
