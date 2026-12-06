#include "core/tweaks/setup_actions.h"

#include <cmath>
#include <format>

namespace md::tweaks {
namespace {

constexpr const wchar_t* kBalanced = L"381b4222-f694-41f0-9685-ff5bb260df2e";
constexpr const wchar_t* kProcessorSubgroup = L"54533251-82be-4824-96c1-47b60b740d00";
constexpr const wchar_t* kBoostMode = L"be337238-0d82-4146-a960-4f3749d470c7";
constexpr const wchar_t* kSleepSubgroup = L"238c9fa8-0aad-41ed-83f4-97be242c8f20";
constexpr const wchar_t* kStandbyTimeout = L"29f6c1db-86da-48c5-9fdb-f2b67b1f44da";
constexpr const wchar_t* kVideoSubgroup = L"7516b95f-f776-4464-8c53-06167f40cc99";
constexpr const wchar_t* kVideoTimeout = L"3c0bc021-c8a8-4e07-a973-6b14cbcb2b7e";

Item base(const std::wstring& id, const std::wstring& title, const std::wstring& explanation)
{
    Item i;
    i.id = id;
    i.title = title;
    i.explanation = explanation;
    i.group = L"setup";
    i.requires_admin = true;
    return i;
}

Step power_step(const std::wstring& scheme, const wchar_t* sub, const wchar_t* setting, bool ac, unsigned value)
{
    return { Op{ OpType::PowerSetting, L"", scheme + L"/" + sub + L"/" + setting, ac ? L"ac" : L"dc" },
             Value::of_text(std::to_wstring(value)) };
}

std::wstring system_drive(const SystemSnapshot& s)
{
    for (const auto& v : s.volumes)
        if (v.system && !v.letter.empty())
            return v.letter.substr(0, 2);
    return L"C:";
}

} // namespace

std::vector<SetupAction> setup_actions(const SystemSnapshot& s)
{
    std::vector<SetupAction> out;
    const auto& p = s.power;

    if (!p.scheme_guid.empty() && p.scheme_kind != L"balanced" && p.scheme_kind != L"custom") {
        Item i = base(L"setup.power-scheme", L"Piano energetico Bilanciato",
                      L"Attiva il piano Bilanciato. Il piano di adesso resta tra quelli disponibili.");
        i.steps.push_back({ Op{ OpType::PowerScheme, L"", L"", L"" }, Value::of_text(kBalanced) });
        out.push_back({ L"power.scheme", std::move(i) });
    }

    const bool boost_off_ac = p.boost_ac && *p.boost_ac == 0;
    const bool boost_off_dc = s.laptop && p.boost_dc && *p.boost_dc == 0;
    if (!p.scheme_guid.empty() && (boost_off_ac || boost_off_dc)) {
        Item i = base(L"setup.boost", L"Boost del processore attivo",
                      L"Rimette la modalità boost del processore al valore predefinito di Windows per questo piano energetico.");
        // Windows' own default for the plan; "Aggressivo" (2) if it cannot be read or is off.
        const unsigned def_ac = p.boost_default_ac && *p.boost_default_ac ? *p.boost_default_ac : 2;
        const unsigned def_dc = p.boost_default_dc && *p.boost_default_dc ? *p.boost_default_dc : 2;
        if (boost_off_ac)
            i.steps.push_back(power_step(p.scheme_guid, kProcessorSubgroup, kBoostMode, true, def_ac));
        if (boost_off_dc)
            i.steps.push_back(power_step(p.scheme_guid, kProcessorSubgroup, kBoostMode, false, def_dc));
        out.push_back({ L"cpu.boost", std::move(i) });
    }

    for (const auto& d : s.displays) {
        const int hz = static_cast<int>(std::lround(d.refresh_hz));
        if (d.gdi_name.empty() || d.max_refresh_hz <= 0 || hz + 1 >= d.max_refresh_hz)
            continue;
        const std::wstring name = d.name.empty() ? d.gdi_name : d.name;
        Item i = base(L"setup.refresh:" + d.device_path, std::format(L"Frequenza di {} a {} Hz", name, d.max_refresh_hz),
                      L"Imposta la frequenza di aggiornamento più alta che il monitor offre alla risoluzione attuale.");
        i.steps.push_back({ Op{ OpType::DisplayRefresh, L"", d.gdi_name, L"" }, Value::of_text(std::to_wstring(d.max_refresh_hz)) });
        out.push_back({ L"display:" + d.device_path + L".refresh", std::move(i) });
    }

    if (s.trim_enabled && !*s.trim_enabled) {
        Item i = base(L"setup.trim", L"TRIM attivo", L"Riattiva il TRIM: gli SSD restano veloci e si consumano meno.");
        i.steps.push_back({ Op{ OpType::Trim, L"", L"", L"" }, Value::of_text(L"on") });
        out.push_back({ L"disk.trim", std::move(i) });
    }

    if (s.game_mode && !*s.game_mode) {
        Item i = base(L"setup.game-mode", L"Modalità gioco attiva", L"Riattiva la modalità gioco di Windows.");
        i.requires_admin = false;
        i.steps.push_back({ Op{ OpType::RegistryValue, L"HKCU", L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled" }, Value::dword(1) });
        out.push_back({ L"game.mode", std::move(i) });
    }

    if (s.windows.system_protection && !*s.windows.system_protection) {
        const std::wstring drive = system_drive(s);
        Item i = base(L"setup.system-protection", L"Protezione sistema su " + drive,
                      L"Attiva la Protezione sistema sul disco di Windows, con lo spazio predefinito di Windows: serve per i punti di ripristino.");
        i.warning = L"Se poi annulli questa modifica, Windows spegne la protezione e cancella i punti di ripristino di " + drive + L".";
        i.steps.push_back({ Op{ OpType::SystemProtection, L"", drive, L"" }, Value::of_text(L"on") });
        out.push_back({ L"win.restore", std::move(i) });
    }
    return out;
}

Item power_timeout_item(const SystemSnapshot& s, bool display, unsigned seconds)
{
    const std::wstring what = display ? L"Spegnimento dello schermo" : L"Sospensione";
    const std::wstring value = seconds == 0 ? L"mai" : seconds % 3600 == 0 ? std::format(L"dopo {} h", seconds / 3600)
                                                                           : std::format(L"dopo {} min", seconds / 60);
    Item i = base(display ? L"setup.display-timeout" : L"setup.sleep-timeout", what + L" " + value,
                  L"Cambia il tempo nel piano energetico attivo" + std::wstring(s.laptop ? L", con l'alimentazione e a batteria." : L"."));
    const wchar_t* sub = display ? kVideoSubgroup : kSleepSubgroup;
    const wchar_t* setting = display ? kVideoTimeout : kStandbyTimeout;
    i.steps.push_back(power_step(s.power.scheme_guid, sub, setting, true, seconds));
    if (s.laptop)
        i.steps.push_back(power_step(s.power.scheme_guid, sub, setting, false, seconds));
    return i;
}

const std::vector<unsigned>& timeout_choices()
{
    static const std::vector<unsigned> choices = { 60, 120, 180, 300, 600, 900, 1200, 1800, 2700, 3600, 7200, 10800, 18000, 0 };
    return choices;
}

} // namespace md::tweaks
