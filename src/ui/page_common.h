#pragma once

// Helpers shared by the pages with data (overview, health, setup).

#include "platform/strings.h"
#include "ui/theme.h"

#include <imgui.h>

#include <string>

namespace md::ui {

inline std::string u8(const std::wstring& s)
{
    return to_utf8(s);
}

// Two-column "label  value" table inside a card.
inline bool begin_info_table(const char* id, float label_width = 170.0f)
{
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit))
        return false;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, px(label_width));
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

inline void info_row(const char* label, const std::string& value)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, color::kTextSecondary);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", value.c_str());
}

} // namespace md::ui
