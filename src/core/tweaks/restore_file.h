#pragma once

// Restore files (plan, 5.9): before changing anything, the app writes the values it is about to
// change into a .reg file in MegaDebloater_data\ripristino. A double click on the file puts them
// back, even without the app. What a .reg file cannot set (hibernation, power, display, System
// Protection...) is written in it as comments with the command that puts it back.

#include "core/tweaks/engine.h"
#include "core/tweaks/model.h"

#include <filesystem>
#include <string>
#include <vector>

namespace md::tweaks {

// One value before the change.
struct SavedValue {
    std::wstring item_title;
    Op op;
    Value before;
};

// Adds to `saved` the current value of every step that is about to change (read-only). A registry
// value whose key does not exist yet also saves that key as absent, so the file removes it: an
// empty key can matter (the classic context menu). Targets already saved are skipped: the first
// reading is the state before.
void add_current_values(Backend& b, const std::wstring& title, const std::vector<Step>& steps, std::vector<SavedValue>& saved);

// Text of the file ("Windows Registry Editor Version 5.00"). The values are put back in reverse
// order; `title` and `when` ("2026-12-06 19:11") go in the header comment.
std::wstring restore_file_text(const std::vector<SavedValue>& saved, const std::wstring& title, const std::wstring& when);

// "2026-12-06 19-11-44 Impostazioni di Windows.reg", without characters a file name cannot hold.
std::wstring restore_file_name(const std::wstring& stamp, const std::wstring& title);

// Writes the text as UTF-16 LE with BOM and CRLF, as regedit expects. Creates the folder.
bool write_restore_file(const std::filesystem::path& file, const std::wstring& text, std::wstring* error);

} // namespace md::tweaks
