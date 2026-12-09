#include "core/tweaks/catalog.h"

#include "core/mail/guide.h"
#include "core/programs.h"
#include "core/settings_link.h"
#include "platform/strings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>

namespace md::tweaks {
namespace {

using json = nlohmann::json;

std::wstring wstr(const json& j, const char* key)
{
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? to_wide(it->get<std::string>()) : std::wstring();
}

std::wstring lower_ascii(std::wstring s)
{
    for (auto& c : s)
        if (c >= L'A' && c <= L'Z')
            c = c - L'A' + L'a';
    return s;
}

// Parses one operation. Only the kinds a catalog item may use: registry values and keys, services,
// hibernation and reserved storage. Display, power and System Restore come from Sistema.
std::optional<Step> parse_step(const json& o, std::wstring& why)
{
    if (!o.is_object()) {
        why = L"un'operazione non è un oggetto";
        return std::nullopt;
    }
    const auto type = op_type_from_name(wstr(o, "type"));
    if (!type) {
        why = L"tipo di operazione sconosciuto: " + wstr(o, "type");
        return std::nullopt;
    }
    Step s;
    s.op.type = *type;
    switch (*type) {
    case OpType::RegistryValue:
    case OpType::RegistryKey: {
        s.op.hive = wstr(o, "hive");
        s.op.key = wstr(o, "key");
        // HKU only for the profile of NetworkService (Delivery Optimization keeps its settings there).
        const bool network_service = s.op.hive == L"HKU" && wstr(o, "key").rfind(L"S-1-5-20\\", 0) == 0;
        if (s.op.hive != L"HKCU" && s.op.hive != L"HKLM" && !network_service) {
            why = L"hive non ammesso (solo HKCU, HKLM e HKU\\S-1-5-20): " + s.op.hive;
            return std::nullopt;
        }
        if (s.op.key.empty() || s.op.key.front() == L'\\' || s.op.key.back() == L'\\' || s.op.key.find(L"\\\\") != std::wstring::npos) {
            why = L"chiave di registro non valida: " + s.op.key;
            return std::nullopt;
        }
        if (*type == OpType::RegistryKey) {
            if (!o.contains("present") || !o["present"].is_boolean()) {
                why = L"manca «present» per la chiave " + s.op.key;
                return std::nullopt;
            }
            s.value = o["present"].get<bool>() ? Value::key_present() : Value::absent();
            return s;
        }
        if (!o.contains("name") || !o["name"].is_string()) {
            why = L"manca il nome del valore in " + s.op.key;
            return std::nullopt;
        }
        s.op.name = wstr(o, "name");
        if (o.value("deleteValue", false)) {
            s.value = Value::absent();
            return s;
        }
        const std::string kind = o.value("kind", std::string());
        const auto v = o.find("value");
        if (v == o.end()) {
            why = L"manca il valore di " + s.op.name;
            return std::nullopt;
        }
        if (kind == "DWord" && v->is_number_unsigned() && v->get<uint64_t>() <= 0xFFFFFFFFull)
            s.value = Value::dword(static_cast<uint32_t>(v->get<uint64_t>()));
        else if (kind == "QWord" && v->is_number_unsigned())
            s.value = Value::qword(v->get<uint64_t>());
        else if ((kind == "String" || kind == "ExpandString") && v->is_string())
            s.value = Value::string(to_wide(v->get<std::string>()), kind == "ExpandString");
        else {
            why = L"tipo o valore non valido per " + s.op.name;
            return std::nullopt;
        }
        // Equivalent states, only for DWORDs: other numbers, or "absent" for a missing value.
        if (const auto also = o.find("alsoMatches"); also != o.end()) {
            if (kind != "DWord" || !also->is_array() || also->empty()) {
                why = L"«alsoMatches» ammesso solo come elenco non vuoto su un DWord: " + s.op.name;
                return std::nullopt;
            }
            for (const auto& a : *also) {
                if (a.is_string() && a.get<std::string>() == "absent")
                    s.also_matches.push_back(Value::absent());
                else if (a.is_number_unsigned() && a.get<uint64_t>() <= 0xFFFFFFFFull)
                    s.also_matches.push_back(Value::dword(static_cast<uint32_t>(a.get<uint64_t>())));
                else {
                    why = L"valore non valido in «alsoMatches» di " + s.op.name;
                    return std::nullopt;
                }
            }
        }
        return s;
    }
    case OpType::Service: {
        s.op.key = wstr(o, "name");
        const std::wstring start = wstr(o, "startType");
        if (s.op.key.empty() || (start != L"auto" && start != L"delayed-auto" && start != L"manual" && start != L"disabled")) {
            why = L"servizio o tipo di avvio non valido";
            return std::nullopt;
        }
        s.value = Value::of_text(start);
        return s;
    }
    case OpType::ScheduledTask:
    case OpType::DesktopApp: {
        s.op.key = wstr(o, "name");
        const std::wstring state = wstr(o, "state");
        const bool task = *type == OpType::ScheduledTask;
        if (task ? (s.op.key.rfind(L"\\Microsoft\\Windows\\", 0) != 0 || (state != L"enabled" && state != L"disabled"))
                 : ((s.op.key != L"edge" && s.op.key != L"onedrive") || (state != L"present" && state != L"absent"))) {
            why = L"operazione non valida: " + s.op.key + L" " + state;
            return std::nullopt;
        }
        s.value = Value::of_text(state);
        // A task that is not on this Windows needs nothing.
        if (task)
            s.also_matches.push_back(Value::of_text(L"missing"));
        return s;
    }
    case OpType::AppSetting: {
        s.op.key = wstr(o, "package");
        s.op.name = wstr(o, "name");
        const bool family_ok = s.op.key.find(L'_') != std::wstring::npos &&
                               std::all_of(s.op.key.begin(), s.op.key.end(), [](wchar_t c) { return iswalnum(c) || c == L'.' || c == L'_' || c == L'-'; });
        if (!family_ok || s.op.name.rfind(L"LocalState\\", 0) != 0 || s.op.name.size() <= 11) {
            why = L"impostazione di app non valida: " + s.op.key + L" " + s.op.name;
            return std::nullopt;
        }
        if (o.value("deleteValue", false)) {
            s.value = Value::absent();
            return s;
        }
        const auto v = o.find("value");
        if (v == o.end() || !v->is_boolean()) {
            why = L"l'impostazione di app vuole «value» vero o falso: " + s.op.name;
            return std::nullopt;
        }
        s.value = Value::of_text(v->get<bool>() ? L"true" : L"false");
        return s;
    }
    case OpType::Appx:
    case OpType::WingetSource: {
        const std::wstring state = wstr(o, "state");
        s.op.key = wstr(o, *type == OpType::Appx ? "package" : "name");
        if (state != L"present" && state != L"absent") {
            why = L"stato non valido (present/absent)";
            return std::nullopt;
        }
        if (*type == OpType::Appx) {
            const bool ok = s.op.key.find(L'_') != std::wstring::npos &&
                            std::all_of(s.op.key.begin(), s.op.key.end(), [](wchar_t c) { return iswalnum(c) || c == L'.' || c == L'_' || c == L'-'; });
            if (!ok) {
                why = L"nome di pacchetto non valido: " + s.op.key;
                return std::nullopt;
            }
        } else if (s.op.key != L"msstore") {
            why = L"sorgente di winget non ammessa: " + s.op.key;
            return std::nullopt;
        }
        s.value = Value::of_text(state);
        return s;
    }
    case OpType::Hibernation:
    case OpType::ReservedStorage: {
        const std::wstring state = wstr(o, "state");
        if (state != L"on" && state != L"off") {
            why = L"stato non valido (on/off)";
            return std::nullopt;
        }
        s.value = Value::of_text(state);
        return s;
    }
    default:
        why = std::wstring(L"operazione non ammessa nel catalogo: ") + op_type_name(*type);
        return std::nullopt;
    }
}

bool parse_steps(const json& item, const char* key, std::vector<Step>& out, std::wstring& why)
{
    const auto list = item.find(key);
    if (list == item.end() || !list->is_array() || list->empty()) {
        why = L"manca l'elenco «" + to_wide(key) + L"»";
        return false;
    }
    for (const auto& o : *list) {
        auto s = parse_step(o, why);
        if (!s)
            return false;
        out.push_back(std::move(*s));
    }
    return true;
}

// Plan, 7.2: Windows Update, Defender, the firewall and services are touched only by Advanced items.
bool touches_protected(const Step& s)
{
    if (s.op.type == OpType::Service || s.op.type == OpType::Hibernation || s.op.type == OpType::ReservedStorage)
        return true;
    // Packages that are never removed (plan, 5.7): only the Microsoft Store, in the Advanced level.
    if (s.op.type == OpType::Appx && is_protected_package(s.op.key))
        return true;
    // Windows' scheduled tasks, Edge and OneDrive: Advanced level only.
    if (s.op.type == OpType::ScheduledTask || s.op.type == OpType::DesktopApp)
        return true;
    const std::wstring k = lower_ascii(s.op.key);
    // «Ricevi gli aggiornamenti appena disponibili» (Windows Update's own preferences) is not Windows Update itself.
    if (k == L"software\\microsoft\\windowsupdate\\ux\\settings")
        return false;
    return k.find(L"windowsupdate") != std::wstring::npos || k.find(L"windows defender") != std::wstring::npos ||
           k.find(L"firewall") != std::wstring::npos || k.find(L"deviceguard") != std::wstring::npos ||
           k.find(L"system32") != std::wstring::npos || k.starts_with(L"system\\currentcontrolset\\services");
}

} // namespace

const Item* Catalog::find(const std::wstring& id) const
{
    for (const auto& i : items)
        if (i.id == id)
            return &i;
    return nullptr;
}

const Group* Catalog::group(const std::wstring& id) const
{
    for (const auto& g : groups)
        if (g.id == id)
            return &g;
    return nullptr;
}

std::wstring Catalog::tab_of(const Item& item) const
{
    const Group* g = group(item.group);
    return g ? g->tab : std::wstring();
}

std::optional<Catalog> parse_catalog(const std::string& text, std::wstring* error)
{
    auto fail = [&](std::wstring why) -> std::optional<Catalog> {
        if (error)
            *error = std::move(why);
        return std::nullopt;
    };
    const json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return fail(L"il catalogo non è un JSON valido");
    const auto t = root.find("tweaks");
    if (t == root.end() || !t->is_object())
        return fail(L"nel catalogo manca la parte «tweaks»");

    Catalog c;
    if (const auto tabs = t->find("tabs"); tabs != t->end() && tabs->is_array())
        for (const auto& tb : *tabs)
            if (tb.is_object())
                c.tabs.push_back({ wstr(tb, "id"), wstr(tb, "title") });
    if (c.tabs.empty())
        return fail(L"il catalogo non ha schede");
    if (const auto groups = t->find("groups"); groups != t->end() && groups->is_array())
        for (const auto& g : *groups)
            if (g.is_object())
                c.groups.push_back({ wstr(g, "id"), wstr(g, "tab"), wstr(g, "title"), wstr(g, "note") });
    if (c.groups.empty())
        return fail(L"il catalogo non ha gruppi");
    for (const auto& g : c.groups)
        if (std::none_of(c.tabs.begin(), c.tabs.end(), [&](const Tab& tb) { return tb.id == g.tab; }))
            return fail(L"il gruppo " + g.id + L" ha una scheda sconosciuta: " + g.tab);

    std::set<std::wstring> ids;
    const auto items = t->find("items");
    if (items == t->end() || !items->is_array())
        return fail(L"il catalogo non ha voci");
    for (const auto& j : *items) {
        if (!j.is_object())
            return fail(L"una voce del catalogo non è un oggetto");
        Item it;
        it.id = wstr(j, "id");
        it.title = wstr(j, "title");
        it.explanation = wstr(j, "explanation");
        it.group = wstr(j, "group");
        const std::wstring risk = wstr(j, "risk");
        it.risk = risk == L"high" ? Risk::High : risk == L"medium" ? Risk::Medium : Risk::Low;
        it.impact = j.value("impact", -1);
        it.suggested = j.value("suggested", false);
        it.advanced = j.value("advanced", false);
        it.requires_admin = j.value("requiresAdmin", false);
        it.min_build = j.value("minBuild", 0ul);
        it.max_build = j.value("maxBuild", 0ul);
        it.restart = wstr(j, "restart");
        it.warning = wstr(j, "warning");
        it.effect = wstr(j, "effect");
        it.drawback = wstr(j, "drawback");
        it.undo_text = wstr(j, "undo");
        if (const auto st = j.find("settings"); st != j.end() && st->is_object()) {
            it.settings_link = wstr(*st, "link");
            it.settings_path = wstr(*st, "path");
        }
        const std::wstring where = it.id.empty() ? L"una voce" : L"la voce " + it.id;
        if (it.id.empty() || it.title.empty() || it.explanation.empty())
            return fail(where + L" non ha id, titolo o spiegazione");
        if (!ids.insert(it.id).second)
            return fail(L"id ripetuto: " + it.id);
        if (!c.group(it.group))
            return fail(where + L" ha un gruppo sconosciuto: " + it.group);
        if (it.impact < 0 || it.impact > kMaxImpact)
            return fail(where + L" non ha l'impatto (da 0 a 3)");
        if (!it.settings_link.empty() && !valid_settings_link(it.settings_link))
            return fail(where + L" ha un collegamento a Windows non ammesso: " + it.settings_link);
        if (!it.settings_link.empty() && it.settings_path.empty())
            return fail(where + L" ha il collegamento a Windows ma non dice il percorso");
        if (!it.restart.empty() && it.restart != L"explorer" && it.restart != L"logoff" && it.restart != L"reboot")
            return fail(where + L" ha un riavvio sconosciuto: " + it.restart);
        std::wstring why;
        if (!parse_steps(j, "operations", it.steps, why) || !parse_steps(j, "windowsDefault", it.windows_default, why))
            return fail(where + L": " + why);
        if (it.advanced && (it.effect.empty() || it.drawback.empty() || it.undo_text.empty()))
            return fail(where + L" è Avanzata ma non spiega effetto, rischio e annullamento");
        if (it.advanced && it.suggested)
            return fail(where + L" è Avanzata: non può essere consigliata");
        if (!it.advanced) {
            const auto bad = [](const std::vector<Step>& v) { return std::any_of(v.begin(), v.end(), touches_protected); };
            if (bad(it.steps) || bad(it.windows_default))
                return fail(where + L" tocca servizi, aggiornamenti o sicurezza: è ammessa solo nel livello Avanzato");
        }
        for (const auto& s : it.steps)
            if (s.op.hive == L"HKLM" || s.op.type != OpType::RegistryValue)
                it.requires_admin = true;
        c.items.push_back(std::move(it));
    }
    return c;
}

std::optional<Catalog> load_catalog(std::wstring* error)
{
    const std::string text = mail::embedded_catalog();
    if (text.empty()) {
        if (error)
            *error = L"il catalogo incorporato non si trova";
        return std::nullopt;
    }
    return parse_catalog(text, error);
}

std::wstring restart_text(const std::wstring& restart)
{
    if (restart == L"explorer")
        return L"Si vede dopo il riavvio di Esplora file";
    if (restart == L"logoff")
        return L"Si vede dopo essere usciti e rientrati in Windows";
    if (restart == L"reboot")
        return L"Si vede dopo il riavvio del PC";
    return {};
}

} // namespace md::tweaks
