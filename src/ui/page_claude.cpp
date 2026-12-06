// «Chiedi a Claude» (plan, 6.2): the report of what the app has read, a CLAUDE.md with the rules,
// and Claude Code opened in a terminal with the question of the page. Read-only: Claude reads and
// advises; every change goes through the app's preview and confirmation.

#include "core/claude.h"
#include "core/data_dir.h"
#include "core/log.h"
#include "core/report.h"
#include "platform/claude.h"
#include "platform/fileops.h"
#include "platform/system.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/cleanup_runner.h"
#include "ui/fonts.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

namespace md::ui {

std::string AppShell::current_report() const
{
    const auto analysis = analysis_.result();
    if (!analysis)
        return {};
    ReportInput input{ *analysis, std::nullopt, {} };
    input.reference = load_reference(info_.data_dir / kReferenceFileName, &input.reference_error);
    input.excluded_paths = settings_.excluded_paths;
    input.settings_error = settings_load_ == SettingsLoad::Invalid ? settings_error_ : std::wstring();
    if (const auto scan = cleanup_.scan())
        input.cleanup = *scan;
    if (catalog_ && tweak_states_) {
        std::vector<CatalogReportRow> rows;
        for (const auto& it : catalog_->items) {
            const auto st = tweak_states_->items.find(it.id);
            if (st == tweak_states_->items.end())
                continue;  // not valid for this build
            const tweaks::Group* g = catalog_->group(it.group);
            rows.push_back({ it.id, g ? g->title : it.group, it.title, it.impact, it.suggested, it.advanced, st->second.readable,
                             st->second.active, st->second.partial, st->second.error });
        }
        input.catalog = std::move(rows);
        input.startup = tweak_states_->startup;
    } else {
        input.catalog_error = catalog_error_;
    }
    if (const auto programs = programs_.state()) {
        input.programs = programs->programs;
        input.programs_error = programs->error;
    }
    return report_markdown(input, L"");
}

void AppShell::ask_claude(const std::wstring& prompt)
{
    const std::filesystem::path dir = info_.data_dir / L"claude";
    const std::string report = current_report();
    if (report.empty()) {
        claude_message_ = L"L'analisi del PC non è ancora pronta: aspetta qualche secondo e riprova.";
        claude_dialog_ = true;
        return;
    }
    std::wstring error;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (!write_file_atomically(dir / L"report.md", report, &error) ||
        !write_file_atomically(dir / L"CLAUDE.md", claude_md_for_report(executable_path().wstring()), &error)) {
        claude_message_ = L"Non riesco a scrivere il rapporto in " + dir.wstring() + L": " + error;
        claude_dialog_ = true;
        log::error(L"Chiedi a Claude: " + claude_message_);
        return;
    }
    const auto claude = find_claude();
    if (claude.empty()) {
        claude_missing_ = true;
        claude_dialog_ = true;
        claude_message_.clear();
        log::info(L"Chiedi a Claude: Claude Code non trovato");
        return;
    }
    if (open_claude(dir, claude, prompt)) {
        log::info(L"Chiedi a Claude: aperto in " + dir.wstring() + L" con «" + safe_prompt(prompt) + L"»");
    } else {
        claude_message_ = L"Non riesco ad aprire il terminale con Claude Code. Il rapporto è comunque in " + dir.wstring() + L".";
        claude_dialog_ = true;
        log::warning(L"Chiedi a Claude: terminale non aperto");
    }
}

void AppShell::ask_claude_nvidia()
{
    const std::filesystem::path dir = info_.data_dir / L"claude" / L"nvidia";
    const auto claude = find_claude();
    if (claude.empty()) {
        claude_missing_ = true;
        claude_dialog_ = true;
        return;
    }
    std::wstring error;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string hardware;
    if (const auto analysis = analysis_.result()) {
        ReportInput input{ *analysis, std::nullopt, {} };
        hardware = report_markdown(input, L"hardware");
    }
    // changes.json is Claude's record of what it changed: never overwritten here.
    if (!write_file_atomically(dir / L".mcp.json", nvidia_mcp_json(), &error) ||
        !write_file_atomically(dir / L"CLAUDE.md", claude_md_for_nvidia(executable_path().wstring()), &error) ||
        (!hardware.empty() && !write_file_atomically(dir / L"report-hardware.md", hardware, &error))) {
        claude_message_ = L"Non riesco a preparare la cartella " + dir.wstring() + L": " + error;
        claude_dialog_ = true;
        log::error(L"NVIDIA App con Claude: " + claude_message_);
        return;
    }
    if (open_claude(dir, claude, prompt_nvidia())) {
        log::info(L"NVIDIA App con Claude: Claude Code aperto in " + dir.wstring());
    } else {
        claude_message_ = L"Non riesco ad aprire il terminale con Claude Code. La cartella è pronta in " + dir.wstring() + L".";
        claude_dialog_ = true;
    }
}

void AppShell::draw_nvidia_card()
{
    // Checked when the card appears and on «Controlla di nuovo», not every frame.
    const ULONGLONG now = GetTickCount64();
    if (nvidia_checked_at_ == 0 || now - nvidia_checked_at_ > 5000) {
        nvidia_checked_at_ = now;
        nvidia_installed_ = nvidia_app_with_mcp_installed();
        nvidia_listening_ = nvidia_installed_ && local_port_listening(kNvidiaMcpPort);
    }
    if (!nvidia_installed_)
        return;
    begin_card("##nvidia");
    card_title("Ripulisci la NVIDIA App con Claude");
    text_secondary("La NVIDIA App resta installata: Claude Code, collegato all'app, ti chiede quali funzioni usi e spegne le altre "
                   "(registrazione, filtri, overlay…) solo dopo il tuo sì. Ogni modifica finisce in changes.json, per poterla annullare. "
                   "Driver, Pannello di controllo NVIDIA, PhysX e audio HDMI non si toccano.");
    ImGui::Dummy({ 0, px(2) });
    if (nvidia_listening_) {
        status_dot(color::kOk);
        ImGui::TextUnformatted("Il collegamento per gli agenti IA della NVIDIA App è acceso.");
        ImGui::Dummy({ 0, px(2) });
        if (primary_button("Ripulisci la NVIDIA App con Claude"))
            ask_claude_nvidia();
        text_tertiary("Claude chiede conferma per ogni azione. Alla fine ti chiederà se spegnere di nuovo il collegamento: finché è acceso, "
                      "qualsiasi programma del PC può comandare la NVIDIA App.");
    } else {
        status_dot(color::kAttention);
        ImGui::TextUnformatted("Il collegamento per gli agenti IA della NVIDIA App è spento.");
        text_secondary("Accendilo nella NVIDIA App: Impostazioni › Funzionalità › «Consenti agli agenti IA di controllare NVIDIA App» "
                       "(in inglese: Settings › Features, l'opzione per gli agenti IA). Poi premi «Controlla di nuovo».");
        ImGui::Dummy({ 0, px(2) });
        if (secondary_button("Controlla di nuovo##nvidia"))
            nvidia_checked_at_ = 0;
    }
    end_card();
}

bool AppShell::claude_button(const char* id, const std::wstring& prompt, bool small)
{
    const std::string label = "Chiedi a Claude##" + std::string(id);
    const bool pressed = small ? secondary_button(label.c_str()) : secondary_button(label.c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Apre Claude Code con il rapporto del PC. Claude legge e consiglia: non cambia niente da solo.");
    if (pressed)
        ask_claude(prompt);
    return pressed;
}

float AppShell::claude_button_width() const
{
    return ImGui::CalcTextSize("Chiedi a Claude").x + ImGui::GetStyle().FramePadding.x * 2;
}

void AppShell::draw_claude_dialog()
{
    constexpr const char* kTitle = "Chiedi a Claude";
    if (claude_dialog_) {
        ImGui::OpenPopup(kTitle);
        claude_dialog_ = false;
    }
    ImGui::SetNextWindowSize({ px(520), 0 });
    if (ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        if (claude_missing_) {
            ImGui::TextWrapped("Claude Code non è installato su questo PC (non è nel PATH né in %%USERPROFILE%%\\.local\\bin).");
            text_secondary("Il rapporto è pronto nella cartella dati, in «claude». Dopo aver installato Claude Code premi di nuovo «Chiedi a Claude».");
            ImGui::Dummy({ 0, px(4) });
            if (primary_button("Apri la pagina di installazione")) {
                if (!open_https_url(kClaudeInstallUrl))
                    log::warning(L"Pagina di installazione di Claude Code non aperta");
                claude_missing_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (secondary_button("Chiudi##claude_missing")) {
                claude_missing_ = false;
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::TextWrapped("%s", u8(claude_message_).c_str());
            ImGui::Dummy({ 0, px(4) });
            if (secondary_button("Chiudi##claude"))
                ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace md::ui
