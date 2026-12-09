// Panoramica (plan, 5.1): the PC, a bar per disk and a summary of each section.

#include "core/format.h"
#include "ui/analysis_runner.h"
#include "ui/app_shell.h"
#include "ui/cleanup_runner.h"
#include "ui/fonts.h"
#include "core/claude.h"
#include "ui/page_common.h"
#include "ui/widgets.h"

#include <algorithm>
#include <format>
#include <map>

namespace md::ui {
namespace {

// Segment colours of the disk bar: blue for your files, greys for Windows (plan, 3).
constexpr ImVec4 kPersonal = color::kAccent;
constexpr ImVec4 kWindows = color::rgb(120, 120, 128);
constexpr ImVec4 kProgramData = color::rgb(96, 96, 104);
constexpr ImVec4 kReserved = color::rgb(78, 78, 86);
constexpr ImVec4 kOther = color::rgb(150, 150, 158);

// Clickable row of the "Sezioni" card: icon, name, summary, number on the right.
bool section_row(const char* id, char32_t icon_cp, const char* name, const std::string& summary, const std::string& number,
                 const ImVec4& number_color)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float line = ImGui::GetTextLineHeight();
    const float height = line + px(16);
    const bool pressed = ImGui::InvisibleButton(id, { width, height });
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered())
        dl->AddRectFilled({ pos.x - px(8), pos.y }, { pos.x + width + px(8), pos.y + height }, ImGui::GetColorU32(color::kNavHover), px(6));
    const float y = pos.y + px(8);
    dl->AddText({ pos.x, y }, ImGui::GetColorU32(color::kTextSecondary), glyph(icon_cp).c_str());
    dl->AddText({ pos.x + px(30), y }, ImGui::GetColorU32(color::kText), name);
    dl->AddText({ pos.x + px(170), y }, ImGui::GetColorU32(color::kTextSecondary), summary.c_str());
    const std::string chevron = glyph(icon::kChevronRight);
    const float cw = ImGui::CalcTextSize(chevron.c_str()).x;
    dl->AddText({ pos.x + width - cw, y }, ImGui::GetColorU32(color::kTextTertiary), chevron.c_str());
    if (!number.empty()) {
        ImGui::PushFont(fonts().semibold, 0.0f);
        const float nw = ImGui::CalcTextSize(number.c_str()).x;
        dl->AddText({ pos.x + width - cw - px(16) - nw, y }, ImGui::GetColorU32(number_color), number.c_str());
        ImGui::PopFont();
    }
    return pressed;
}

std::string memory_summary(const SystemSnapshot& s)
{
    std::string out = u8(fmt::bytes(s.ram_installed()));
    if (s.memory.empty())
        return out;
    std::map<uint64_t, int> sizes;
    int speed = 0;
    for (const auto& m : s.memory) {
        ++sizes[m.capacity];
        if (m.configured_mts > 0)
            speed = speed == 0 ? m.configured_mts : std::min(speed, m.configured_mts);
    }
    std::string layout;
    for (const auto& [size, n] : sizes)
        layout += (layout.empty() ? "" : " + ") + std::format("{} × {}", n, u8(fmt::bytes(size)));
    out += " · " + layout;
    if (speed > 0)
        out += std::format(" a {} MT/s", speed);
    return out;
}

void draw_volume(const SystemSnapshot& s, const VolumeInfo& v, bool measuring, uint64_t removable)
{
    const DiskInfo* disk = nullptr;
    for (const auto& d : s.disks)
        if (d.number == v.disk_number)
            disk = &d;

    // Title line: "C:  Netac NVMe SSD 1TB · NVMe"      "860 GB liberi su 930 GB"
    const float right_edge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(fonts().semibold, 0.0f);
    ImGui::TextUnformatted(u8(v.letter).c_str());
    ImGui::PopFont();
    ImGui::SameLine(0, px(10));
    std::string what = disk ? u8(disk->model) + " · " + u8(disk->bus) : (v.label.empty() ? std::string("Disco") : u8(v.label));
    if (v.system)
        what += " · Windows";
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextUnformatted(what.c_str());
    ImGui::PopStyleColor();
    const std::string free_text = std::format("{} liberi su {}", u8(fmt::bytes(v.free)), u8(fmt::bytes(v.size)));
    const float fw = ImGui::CalcTextSize(free_text.c_str()).x;
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right_edge - fw));
    ImGui::TextUnformatted(free_text.c_str());

    const double total = v.size ? static_cast<double>(v.size) : 1.0;
    SpaceBreakdown b = v.space;
    // "Si può togliere" (plan, 5.1) is part of the used space: it is taken from the program data
    // (caches, temporary files), then from Windows (update caches, Windows.old), then from the rest.
    uint64_t cut = 0;
    if (b.scanned) {
        uint64_t left = removable;
        for (uint64_t* part : { &b.program_data, &b.windows_programs, &b.other, &b.personal }) {
            const uint64_t take = std::min(left, *part);
            *part -= take;
            left -= take;
            cut += take;
        }
    }
    std::vector<BarSegment> segs;
    if (b.scanned) {
        auto add = [&](uint64_t bytes, ImVec4 col, const char* label) {
            if (bytes == 0)
                return;
            segs.push_back({ bytes / total, col, std::format("{} {}", label, u8(fmt::bytes(bytes))) });
        };
        add(b.personal, kPersonal, "File tuoi");
        add(b.windows_programs, kWindows, "Windows e programmi");
        add(b.program_data, kProgramData, "Dati dei programmi");
        add(b.reserved, kReserved, "Riservato");
        add(b.other, kOther, "Altro");
        add(cut, color::kRemovable, "Si può togliere");
    } else {
        const uint64_t used = v.size > v.free ? v.size - v.free : 0;
        segs.push_back({ used / total, kWindows, measuring ? "Calcolo in corso…" : u8(fmt::bytes(used)) + " usati" });
    }
    ImGui::Dummy({ 0, px(2) });
    segment_bar(("##bar" + u8(v.letter)).c_str(), segs, px(30));

    if (b.scanned) {
        std::string detail;
        auto part = [&](uint64_t bytes, const char* label) {
            if (bytes)
                detail += (detail.empty() ? "" : " · ") + std::string(label) + " " + u8(fmt::bytes(bytes));
        };
        part(b.personal, v.system ? "File personali" : "File");
        part(b.windows_programs, "Windows e programmi");
        part(b.program_data, "Dati dei programmi");
        part(b.reserved, "Riservato a Windows");
        part(b.other, "Altre cartelle");
        part(cut, "Si può togliere");
        text_secondary(detail.c_str());
        if (b.skipped_files)
            text_tertiary(std::format("{} cartelle non leggibili non sono state contate: il resto va in «Windows e programmi».",
                                      u8(fmt::number(b.skipped_files)))
                              .c_str());
    }
    ImGui::Dummy({ 0, px(6) });
}

} // namespace

bool AppShell::draw_analysis_header(const char* title, const std::string& summary, const char* button, const std::wstring& claude_prompt)
{
    const auto result = analysis_.result();
    // The page is capped in width (very wide monitors): right-align to the cap, not to the window.
    const float right_edge = ImGui::GetCursorPosX() + ImGui::CalcItemWidth();
    ImGui::PushFont(fonts().semibold, font_size::kTitle);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();

    const bool running = analysis_.running();
    std::string status;
    if (result)
        status = "Ultima analisi: " + u8(fmt::when_utc_ticks(result->snapshot.taken_at));
    if (running)
        status = u8(analysis_.progress());
    if (!summary.empty() && result && !running)
        status = summary + "   ·   " + status;

    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(status.c_str());
    ImGui::PopStyleColor();

    const std::string label = glyph(icon::kRefresh) + "  " + button;
    const float bw = ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
    const float cw = claude_prompt.empty() ? 0.0f : claude_button_width() + px(8);
    // SameLine(x) would add the page group's offset: place the button with SetCursorPosX instead.
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + px(12), right_edge - bw - cw));
    if (!claude_prompt.empty()) {
        ImGui::BeginDisabled(!result);
        claude_button(title, claude_prompt);
        ImGui::EndDisabled();
        ImGui::SameLine(0, px(8));
    }
    ImGui::BeginDisabled(running);
    if (secondary_button(label.c_str()))
        analysis_.start();
    ImGui::EndDisabled();
    ImGui::Dummy({ 0, px(10) });
    draw_account_banner();

    if (!result) {
        begin_card("##loading");
        icon_text(icon::kRefresh, color::kAccentText, "Sto leggendo il PC…");
        text_secondary("L'analisi legge soltanto: non cambia niente. Di solito bastano pochi secondi.");
        end_card();
        return false;
    }
    return true;
}

void AppShell::draw_overview_page()
{
    const auto a = analysis_.result();
    // The page is «Panoramica»; the PC's name goes in the line below, with the time of the analysis.
    const std::string pc = a ? u8(pc_display_name(a->snapshot)) : std::string();
    if (!draw_analysis_header("Panoramica", pc, "Analizza di nuovo", prompt_overview()))
        return;
    const SystemSnapshot& s = a->snapshot;

    begin_card("##pc");
    card_title("Il tuo PC");
    if (begin_info_table("##pc_table", 140)) {
        info_row("Processore", std::format("{} · {} core, {} thread", u8(short_cpu_name(s.cpu.name)), s.cpu.cores, s.cpu.threads));
        for (const auto& g : s.gpus)
            info_row("Scheda video", u8(g.name) + (g.vram ? " · " + u8(fmt::bytes(g.vram)) : ""));
        info_row("Memoria", memory_summary(s));
        info_row("Windows", u8(s.windows.version.to_string()));
        std::string kind = s.laptop ? "Portatile" : "PC fisso";
        if (s.power.has_battery && s.power.battery_percent >= 0)
            kind += std::format(" · batteria al {}%", s.power.battery_percent);
        info_row("Tipo", kind);
        ImGui::EndTable();
    }
    end_card();

    begin_card("##disks");
    card_title("Dischi");
    const auto scan = cleanup_.scan();
    for (const auto& v : s.volumes)
        draw_volume(s, v, analysis_.measuring_space(), scan ? scan->removable_on(v.letter) : 0);
    legend_item(kPersonal, "File tuoi");
    legend_item(kWindows, "Windows e programmi");
    legend_item(color::kRemovable, "Si può togliere");
    legend_item(color::kTextTertiary, "Libero", true);
    ImGui::NewLine();
    if (scan) {
        const uint64_t removable = scan->total_bytes() + scan->recycle_bin.bytes;
        const int n = scan->removable_count();
        std::string line = std::format("{} si possono togliere", u8(fmt::bytes(removable)));
        if (scan->recycle_bin.bytes > 0 && n > 1)
            line += std::format(": Cestino e {}", n - 1 == 1 ? std::string("un'altra voce") : std::format("altre {} voci", n - 1));
        else if (n > 0)
            line += n == 1 ? ": 1 voce" : std::format(": {} voci", n);
        text_tertiary((line + ". Le voci «Da rivedere» sono comprese.").c_str());
    }
    end_card();

    begin_card("##sections");
    card_title("Sezioni");
    int health_attention = 0, health_warnings = 0;
    for (const auto& g : a->health) {
        if (g.status == Status::Attention)
            ++health_attention;
        if (g.status == Status::Warning)
            ++health_warnings;
    }
    health_attention += count_checks(a->disk_health).attention + count_checks(a->security).attention;
    health_warnings += count_checks(a->disk_health).warning + count_checks(a->security).warning;
    // The number on the right: what to fix first, otherwise the warnings, otherwise a check mark.
    auto badge = [](int attention, int warnings) {
        return attention ? std::to_string(attention) : (warnings ? std::to_string(warnings) : glyph(icon::kCheckMark));
    };
    auto badge_color = [](int attention, int warnings) {
        return attention ? color::kAttention : (warnings ? color::kWarning : color::kOk);
    };
    auto with_warnings = [](std::string text, int warnings) {
        if (warnings == 1)
            text += " · 1 avviso";
        else if (warnings > 1)
            text += std::format(" · {} avvisi", warnings);
        return text;
    };
    const CheckCounts setup = count_checks(a->setup);

    if (section_row("##s_health", icon::kHealth, "Salute",
                    with_warnings(health_attention == 1 ? std::string("1 cosa da guardare")
                                  : health_attention    ? std::format("{} cose da guardare", health_attention)
                                                        : std::string("Niente da guardare"),
                                  health_warnings),
                    badge(health_attention, health_warnings), badge_color(health_attention, health_warnings)))
        select(Section::Health);
    int suggested_tweaks = 0;
    if (catalog_)
        for (const auto& it : catalog_->items) {
            const auto* st = tweak_state(it.id);
            if (it.suggested && st && st->readable && !st->active && it.valid_for(a->snapshot.windows.version.build))
                ++suggested_tweaks;
        }
    if (section_row("##s_setup", icon::kChecklist, "Sistema",
                    with_warnings(std::format("{} da sistemare", setup.attention), setup.warning) +
                        std::format(" · {} già a posto su {}", setup.ok, setup.total()),
                    badge(setup.attention, setup.warning), badge_color(setup.attention, setup.warning)))
        select(Section::System);
    {
        int starting = 0;
        if (tweak_states_)
            for (const auto& e : tweak_states_->startup)
                starting += e.enabled ? 1 : 0;
        std::string summary = suggested_tweaks == 1 ? std::string("1 impostazione consigliata da attivare")
                              : suggested_tweaks    ? std::format("{} impostazioni consigliate da attivare", suggested_tweaks)
                                                    : std::string("Impostazioni consigliate tutte attive");
        if (tweak_states_)
            summary += starting == 1 ? std::string(" · 1 programma all'avvio") : std::format(" · {} programmi all'avvio", starting);
        // After an update of Windows: what changed since the reference of the settings.
        if (const auto* cmp = settings_comparison(); cmp && !cmp->differences.empty())
            summary += cmp->differences.size() == 1 ? std::string(" · 1 differenza dal riferimento")
                                                    : std::format(" · {} differenze dal riferimento", cmp->differences.size());
        if (section_row("##s_debloat", icon::kDebloat, "Debloat", summary, suggested_tweaks ? std::to_string(suggested_tweaks) : "",
                        color::kAttention))
            select(Section::Debloat);
    }
    {
        std::string summary = "Calcolo in corso…";
        std::string number;
        if (scan) {
            const uint64_t chosen = [&] {
                uint64_t total = 0;
                for (const auto& c : scan->categories)
                    if (c.selected_by_default() && c.selectable())
                        total += c.bytes;
                return total;
            }();
            summary = std::format("{} subito, {} contando le voci da rivedere e il Cestino", u8(fmt::bytes(chosen)),
                                  u8(fmt::bytes(scan->total_bytes() + scan->recycle_bin.bytes)));
            number = u8(fmt::bytes(chosen));
        }
        if (section_row("##s_clean", icon::kBroom, "Pulizia", summary, number, color::kRemovable))
            select(Section::Cleanup);
    }
    {
        std::string summary = "Le cartelle più grandi di ogni disco";
        for (const auto& v : a->snapshot.volumes)
            if (v.system)
                if (const auto r = space_.result(v.letter)) {
                    const SpaceNode* big = largest_folder(r->scan.root);
                    if (big != &r->scan.root)
                        summary = "La cartella più grande è " + u8(big->name) + ", " + u8(fmt::bytes(big->bytes));
                }
        if (section_row("##s_space", icon::kHardDrive, "Spazio", summary, "", color::kText))
            select(Section::Space);
    }
    {
        const auto programs = programs_.state();
        std::string summary = "Li sto leggendo…", number;
        if (programs) {
            uint64_t total = 0;
            for (const auto& p : programs->programs)
                total += p.size_known ? p.size : 0;
            summary = std::format("{} programmi installati · {}{}", programs->programs.size(), programs->sizes_done ? "" : "almeno ",
                                  u8(fmt::bytes(total)));
            number = std::to_string(programs->programs.size());
        }
        if (section_row("##s_programs", icon::kAllApps, "Programmi", summary, number, color::kText))
            select(Section::Programs);
    }
    {
        const auto mail = mail_.state();
        size_t expired = 0;
        for (const auto& acc : mail->accounts)
            expired += acc.needs_reconnect ? 1 : 0;
        std::string summary = mail->accounts.empty() ? "Da collegare: bastano un paio di minuti"
                              : mail->accounts.size() == 1                  ? "1 casella collegata"
                                                                            : std::format("{} caselle collegate", mail->accounts.size());
        if (expired)
            summary += expired == 1 ? " · 1 da ricollegare" : std::format(" · {} da ricollegare", expired);
        if (section_row("##s_mail", icon::kMail, "Posta", summary, expired ? std::to_string(expired) : "", color::kAttention))
            select(Section::Mail);
    }
    end_card();

    ImGui::Dummy({ 0, px(4) });
    icon_text(icon::kShield, color::kOk, "Niente viene cancellato senza la tua conferma.");
}

} // namespace md::ui
