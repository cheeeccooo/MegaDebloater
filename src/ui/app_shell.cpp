#include "ui/app_shell.h"

#include "ui/analysis_runner.h"
#include "ui/cleanup_runner.h"

#include "core/log.h"
#include "platform/strings.h"
#include "platform/system.h"
#include "ui/fonts.h"
#include "ui/theme.h"
#include "ui/widgets.h"

#include <algorithm>
#include <array>
#include <format>
#include <initializer_list>

namespace md::ui {
namespace {

struct PageInfo {
    Section id;
    char32_t icon;
    const char* nav_label;
    const char* subtitle;
    const char* milestone;                    // when the content arrives
    std::initializer_list<const char*> coming; // what the page will show
};

const std::array<PageInfo, 10>& pages()
{
    static const std::array<PageInfo, 10> list = { {
        { Section::Overview, icon::kHome, "Panoramica", "Lo stato del tuo PC a colpo d'occhio.", "M1",
          { "Modello del PC, processore, scheda video, memoria e versione di Windows.",
            "Una barra per ogni disco: file tuoi, Windows e programmi, quello che si può togliere e lo spazio libero.",
            "Il riassunto di ogni sezione." } },
        { Section::Cleanup, icon::kBroom, "Pulizia", "Libera spazio togliendo file temporanei e cache.", "M2",
          { "File temporanei, cache di Windows Update e di Ottimizzazione recapito, miniature.",
            "Cache dei browser installati e degli strumenti per sviluppatori (conda, pip, npm).",
            "Il totale prima di cancellare e il riepilogo alla fine. Il Cestino si sceglie a parte." } },
        { Section::Space, icon::kHardDrive, "Spazio", "Scopri cosa occupa i tuoi dischi.", "M6",
          { "Le cartelle più grandi di ogni disco, ad albero.",
            "Un clic per aprirle in Esplora file. Da qui non si cancella niente." } },
        { Section::Programs, icon::kAllApps, "Programmi", "Programmi installati e aggiornamenti.", "M5",
          { "Tutti i programmi installati, con dimensione e disinstallazione.",
            "Gli aggiornamenti disponibili con winget, uno alla volta o tutti insieme." } },
        { Section::Health, icon::kHealth, "Salute", "Errori, dischi e sicurezza del PC.", "M1",
          { "Gli errori degli ultimi 30 giorni raggruppati per causa, con cosa significano e cosa fare.",
            "Salute e usura dei dischi.",
            "Defender, firewall, Secure Boot, TPM, BitLocker e attivazione di Windows." } },
        { Section::Mail, icon::kMail, "Posta", "Fai ordine nelle tue caselle Gmail.", "M3",
          { "Una guida passo passo per collegare le tue caselle Gmail.",
            "Le iscrizioni e i mittenti che non leggi mai, ricavati solo dalle intestazioni delle mail.",
            "Disiscrizione, Cestino e blocco dei mittenti." } },
        { Section::System, icon::kChecklist, "Sistema", "Controlla che il PC sia configurato bene.", "M1 (controllo) e M4 (sistemazioni)",
          { "Il controllo capillare di RAM, processore, scheda video, dischi, monitor, rete e firmware.",
            "Il confronto con un riferimento salvato, utile dopo un aggiornamento del BIOS." } },
        { Section::Debloat, icon::kDebloat, "Debloat", "Togli quello che non ti serve.", "M4",
          { "I programmi che partono all'accensione.",
            "Le impostazioni di Windows divise per argomento, ognuna con un interruttore.",
            "In fondo a ogni scheda la zona pericolosa." } },
        { Section::Monitor, icon::kMonitor, "Monitor", "Cosa gira sul PC, quanto pesa e come fermarlo a mano.", "M7",
          { "I processi in esecuzione, raggruppati, con CPU, memoria e disco.",
            "Cosa pesa di più nel tempo, con i consigli e i passi da fare a mano." } },
        { Section::Settings, icon::kSettings, "Impostazioni", "Versione, dati dell'app e preferenze.", "", {} },
    } };
    return list;
}

const PageInfo& page(Section s) { return pages()[static_cast<size_t>(s)]; }

constexpr Section kMainSections[] = { Section::Overview, Section::Cleanup, Section::Space, Section::Programs,
                                      Section::Health,   Section::Mail,    Section::System,   Section::Debloat, Section::Monitor };
constexpr Section kBottomSections[] = { Section::Settings };

// Two-column "label  value" row inside a table.
void info_row(const char* label, const std::string& value)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.c_str());
}

bool begin_info_table(const char* id)
{
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit))
        return false;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, px(170));
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

} // namespace

const char* section_slug(Section s)
{
    static constexpr const char* kSlugs[kSectionCount] = { "panoramica", "pulizia", "spazio",  "programmi",   "salute",
                                                           "posta",      "sistema", "debloat", "monitor", "impostazioni" };
    return kSlugs[static_cast<size_t>(s)];
}

AppShell::AppShell(StartupInfo info, AnalysisRunner& analysis, CleanupRunner& cleanup, CleanupPaths cleanup_paths, MailRunner& mail,
                   TweakRunner& tweaks, ProgramsRunner& programs, SpaceRunner& space)
    : info_(std::move(info)), analysis_(analysis), cleanup_(cleanup), cleanup_paths_(std::move(cleanup_paths)), mail_(mail), tweaks_(tweaks),
      programs_(programs), space_(space)
{
    catalog_ = tweaks::load_catalog(&catalog_error_);
    if (!catalog_)
        log::error(L"Catalogo delle impostazioni non leggibile: " + catalog_error_);
    mail_guide_ = mail::load_guide(info_.data_dir, &mail_guide_note_);
    if (!mail_guide_note_.empty())
        log::warning(L"Posta: " + mail_guide_note_);
    if (!mail_guide_)
        log::error(L"Posta: la guida incorporata non si legge");
    settings_load_ = load_settings(settings_path(), settings_, &settings_error_);
    analysis_.set_health_marks(settings_.health_resolved);
    if (settings_load_ == SettingsLoad::Invalid)
        log::error(L"Impostazioni non leggibili, pulizia bloccata: " + settings_error_);
}

const std::vector<std::filesystem::path>& AppShell::excluded_paths() const
{
    return settings_.excluded_paths;
}

bool AppShell::cleanup_allowed() const
{
    return settings_load_ != SettingsLoad::Invalid;
}

void AppShell::expand_examples()
{
    const auto a = analysis_.result();
    if (!a)
        return;
    if (const auto scan = cleanup_.scan(); scan && !scan->categories.empty())
        expanded_.insert("clean:" + to_utf8(scan->categories.front().id));
    if (!a->health.empty())
        expanded_.insert("err:" + to_utf8(a->health.front().id));
    // The first item of Sistema (visible at the top of the capture), and the first item to fix.
    if (!a->setup.empty() && !a->setup.front().items.empty())
        expanded_.insert("setup:" + to_utf8(a->setup.front().id) + ":" + to_utf8(a->setup.front().items.front().id));
    for (const auto& g : a->setup)
        for (const auto& i : g.items)
            if (i.status == Status::Attention || i.status == Status::Warning) {
                expanded_.insert("setup:" + to_utf8(g.id) + ":" + to_utf8(i.id));
                return;
            }
}

void AppShell::toggle(const std::string& id)
{
    if (!expanded_.erase(id))
        expanded_.insert(id);
}

void AppShell::draw()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    constexpr ImGuiWindowFlags root_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    poll_cleanup();
    poll_mail();
    poll_tweaks();
    poll_programs();
    ImGui::Begin("##root", nullptr, root_flags);
    draw_sidebar();
    ImGui::SameLine(0, 0);
    draw_content();
    // Outside the content child (Sistema and Debloat open them): same spacing as the pages.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(28), px(24) });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { px(8), px(8) });
    draw_tweak_confirmations();
    draw_claude_dialog();
    ImGui::PopStyleVar(2);
    ImGui::End();
}

void AppShell::draw_sidebar()
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, color::kSidebar);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(12), px(16) });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { px(4), px(4) });
    ImGui::BeginChild("##sidebar", { px(248), 0 }, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar);

    // App name with its mark: a rounded accent square with the Debloat icon.
    {
        ImGui::Dummy({ 0, px(6) });
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float mark = px(30);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 a = { pos.x + px(10), pos.y }, b = { a.x + mark, a.y + mark };
        dl->AddRectFilled(a, b, ImGui::GetColorU32(color::kAccent), px(8));
        const std::string icon_utf8 = glyph(icon::kDebloat);
        const ImVec2 is = ImGui::CalcTextSize(icon_utf8.c_str());
        dl->AddText({ a.x + (mark - is.x) * 0.5f, a.y + (mark - is.y) * 0.5f }, ImGui::GetColorU32(color::rgb(255, 255, 255)), icon_utf8.c_str());
        ImGui::PushFont(fonts().semibold, font_size::kSubtitle);
        const float th = ImGui::GetTextLineHeight();
        dl->AddText({ b.x + px(12), a.y + (mark - th) * 0.5f }, ImGui::GetColorU32(color::kText), "MegaDebloater");
        ImGui::PopFont();
        ImGui::Dummy({ 0, mark });
        ImGui::Dummy({ 0, px(18) });
    }

    for (Section s : kMainSections) {
        const PageInfo& p = page(s);
        if (nav_item(p.nav_label, p.icon, p.nav_label, current_ == s))
            current_ = s;
    }

    // Bottom group: Settings and the version, anchored to the bottom edge.
    const float item_h = px(40);
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float version_h = ImGui::GetTextLineHeight() + px(10);
    const float bottom_h = 2 * item_h + spacing + version_h;
    const float target_y = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - bottom_h;
    if (target_y > ImGui::GetCursorPosY())
        ImGui::SetCursorPosY(target_y);

    {
        // A thin line between the pages and Impostazioni.
        const ImVec2 lp = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine({ lp.x + px(10), lp.y - px(6) }, { lp.x + ImGui::GetContentRegionAvail().x - px(10), lp.y - px(6) },
                                            ImGui::GetColorU32(color::kBorder), px(1));
    }
    for (Section s : kBottomSections) {
        const PageInfo& p = page(s);
        if (nav_item(p.nav_label, p.icon, p.nav_label, current_ == s))
            current_ = s;
    }
    ImGui::Dummy({ 0, px(6) });
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(14));
    ImGui::PushFont(nullptr, font_size::kSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextTertiary);
    ImGui::TextUnformatted(std::format("Versione {}", to_utf8(info_.version)).c_str());
    ImGui::PopStyleColor();
    ImGui::PopFont();

    // Edge between the sidebar and the content.
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    ImGui::GetWindowDrawList()->AddLine({ wp.x + ws.x - px(1), wp.y }, { wp.x + ws.x - px(1), wp.y + ws.y }, ImGui::GetColorU32(color::kBorder), px(1));
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void AppShell::draw_content()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(40), px(32) });
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { px(8), px(8) });
    ImGui::BeginChild("##content", { 0, 0 }, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);

    // Very wide monitors (e.g. 3440 px): keep lines readable.
    const float max_width = px(1100);
    const float avail = ImGui::GetContentRegionAvail().x;
    const float width = std::min(avail, max_width);
    ImGui::PushItemWidth(width); // cards take their width from here
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::PushID(static_cast<int>(current_));

    const PageInfo& p = page(current_);
    switch (current_) {
    case Section::Overview:
        draw_overview_page();
        break;
    case Section::Health:
        draw_health_page();
        break;
    case Section::System:
        draw_system_page();
        break;
    case Section::Debloat:
        draw_debloat_page();
        break;
    case Section::Cleanup:
        draw_cleanup_page();
        break;
    case Section::Programs:
        draw_programs_page();
        break;
    case Section::Space:
        draw_space_page();
        break;
    case Section::Monitor:
        draw_monitor_page();
        break;
    case Section::Mail:
        draw_account_banner();
        draw_mail_page();
        break;
    case Section::Settings:
        page_header(p.nav_label, p.subtitle);
        draw_account_banner();
        draw_settings_page();
        break;
    default:
        page_header(p.nav_label, p.subtitle);
        draw_account_banner();
        draw_placeholder_page();
        break;
    }

    ImGui::PopID();
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::PopItemWidth();

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void AppShell::draw_account_banner()
{
    if (!info_.account.known || info_.account.same_user)
        return;
    begin_card("##account", color::rgb(60, 44, 24));
    status_dot(color::kAttention);
    ImGui::TextUnformatted("L'app sta usando un altro account");
    const std::string text = std::format(
        "Hai aperto l'app con i diritti di {}, ma sul PC è collegato {}. Le impostazioni personali "
        "(Start, app dello Store, programmi all'avvio, cache) riguarderanno l'account {}.",
        to_utf8(info_.account.process_user), to_utf8(info_.account.session_user), to_utf8(info_.account.process_user));
    text_secondary(text.c_str());
    end_card();
}

void AppShell::draw_placeholder_page()
{
    const PageInfo& p = page(current_);
    begin_card("##coming");
    icon_text(icon::kInfo, color::kAccentText, std::format("Questa sezione arriva con la tappa {}", p.milestone).c_str());
    ImGui::Dummy({ 0, px(2) });
    for (const char* line : p.coming) {
        ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
        ImGui::Bullet();
        ImGui::TextWrapped("%s", line);
        ImGui::PopStyleColor();
    }
    end_card();
}

void AppShell::draw_settings_page()
{
    begin_card("##app");
    card_title("App");
    if (begin_info_table("##app_table")) {
        info_row("Versione", to_utf8(info_.version));
        info_row("Windows", to_utf8(info_.windows));
        ImGui::EndTable();
    }
    end_card();

    draw_cleanup_settings_card();
    draw_cleanup_defaults_card();
    draw_mail_settings_card();

    begin_card("##data");
    card_title("Dati dell'app");
    text_secondary("Tutti i dati stanno accanto al programma. L'app non scrive altrove e non usa il registro per le sue impostazioni.");
    ImGui::Dummy({ 0, px(2) });
    if (begin_info_table("##data_table")) {
        info_row("Cartella dati", to_utf8(info_.data_dir.wstring()));
        info_row("Log di oggi", info_.log_file.empty() ? "non aperto in questa modalità" : to_utf8(info_.log_file.wstring()));
        ImGui::EndTable();
    }
    ImGui::Dummy({ 0, px(2) });
    if (secondary_button((glyph(icon::kFolderOpen) + "  Apri la cartella dati").c_str())) {
        if (!open_folder(info_.data_dir))
            log::warning(L"Impossibile aprire la cartella dati in Esplora file: " + info_.data_dir.wstring());
    }
    end_card();

    begin_card("##rights");
    card_title("Diritti");
    if (info_.elevated) {
        status_dot(color::kOk);
        ImGui::TextUnformatted("L'app ha i diritti di amministratore.");
    } else {
        status_dot(color::kAttention);
        ImGui::TextUnformatted("L'app non ha i diritti di amministratore.");
    }
    if (begin_info_table("##rights_table")) {
        info_row("Account dell'app", info_.account.process_user.empty() ? "non letto" : to_utf8(info_.account.process_user));
        info_row("Account collegato", info_.account.session_user.empty() ? "non letto" : to_utf8(info_.account.session_user));
        ImGui::EndTable();
    }
    end_card();

    begin_card("##look");
    card_title("Aspetto");
    if (begin_info_table("##look_table")) {
        const Fonts& f = fonts();
        info_row("Testo", to_utf8(f.body_file));
        info_row("Titoli", to_utf8(f.semibold_file));
        info_row("Icone", to_utf8(f.icon_file));
        info_row("Scala dello schermo", std::format("{:.0f}%", dpi_scale() * 100.0f));
        ImGui::EndTable();
    }
    end_card();
}

} // namespace md::ui
