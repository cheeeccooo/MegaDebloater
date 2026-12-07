#include "core/snapshot.h"

#include <cwctype>

namespace md {

int memory_speed_from_part_number(const std::wstring& part)
{
    // Look for a run of digits followed by a timing letter (C = CAS latency on most brands, J on G.Skill):
    // 4 digits = MT/s ("6000C36"), 3 digits = tens of MT/s ("640C32"), 2 digits = hundreds ("48C40").
    // A plain 4-digit run in the plausible range also counts ("6400 Series", "F4-3200C16").
    int best = 0;
    const size_t n = part.size();
    for (size_t i = 0; i < n;) {
        if (!std::iswdigit(part[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < n && std::iswdigit(part[j]))
            ++j;
        const size_t len = j - i;
        const int value = len <= 5 ? std::stoi(part.substr(i, len)) : 0;
        const wchar_t next = j < n ? static_cast<wchar_t>(std::towupper(part[j])) : L'\0';
        const bool timing_follows = (next == L'C' || next == L'J') && j + 1 < n && std::iswdigit(part[j + 1]);
        int mts = 0;
        if (len == 4 && value >= 1600 && value <= 12000)
            mts = value;
        else if (timing_follows && len == 3)
            mts = value * 10;
        else if (timing_follows && len == 2)
            mts = value * 100;
        if (mts >= 1600 && mts <= 12000 && mts > best)
            best = mts;
        i = j;
    }
    return best;
}

wchar_t memory_channel(const std::wstring& bank, const std::wstring& slot)
{
    auto upper = [](std::wstring s) {
        for (auto& c : s)
            c = static_cast<wchar_t>(std::towupper(c));
        return s;
    };
    // "P0 CHANNEL A", "BANK 0 / CHANNEL B", "ChannelA-DIMM0"
    for (const std::wstring& text : { upper(bank), upper(slot) }) {
        const size_t pos = text.find(L"CHANNEL");
        if (pos != std::wstring::npos) {
            size_t k = pos + 7;
            while (k < text.size() && (text[k] == L' ' || text[k] == L'_' || text[k] == L'-'))
                ++k;
            if (k < text.size() && text[k] >= L'A' && text[k] <= L'H')
                return text[k];
        }
    }
    // "DIMM_A2", "DIMM A1", "A1_DIMM0"
    const std::wstring s = upper(slot);
    const size_t dimm = s.find(L"DIMM");
    if (dimm != std::wstring::npos) {
        size_t k = dimm + 4;
        while (k < s.size() && (s[k] == L' ' || s[k] == L'_' || s[k] == L'-'))
            ++k;
        if (k + 1 < s.size() && s[k] >= L'A' && s[k] <= L'H' && std::iswdigit(s[k + 1]))
            return s[k];
    }
    if (s.size() >= 2 && s[0] >= L'A' && s[0] <= L'H' && std::iswdigit(s[1]) && (s.size() == 2 || !std::iswalnum(s[2])))
        return s[0];
    return 0;
}

uint64_t network_speed_from_text(const std::wstring& text)
{
    uint64_t best = 0;
    std::wstring t;
    for (wchar_t c : text)
        t += static_cast<wchar_t>(std::towlower(c));
    for (size_t i = 0; i < t.size(); ++i) {
        if (!std::iswdigit(t[i]) || (i > 0 && (std::iswdigit(t[i - 1]) || t[i - 1] == L'.' || t[i - 1] == L',')))
            continue;
        size_t j = i;
        double value = 0;
        while (j < t.size() && std::iswdigit(t[j]))
            value = value * 10 + (t[j++] - L'0');
        if (j + 1 < t.size() && (t[j] == L'.' || t[j] == L',') && std::iswdigit(t[j + 1])) {
            double scale = 0.1;
            ++j;
            while (j < t.size() && std::iswdigit(t[j])) {
                value += (t[j++] - L'0') * scale;
                scale /= 10;
            }
        }
        while (j < t.size() && t[j] == L' ')
            ++j;
        const std::wstring_view rest = std::wstring_view(t).substr(j);
        uint64_t bps = 0;
        if (rest.starts_with(L"gbps") || rest.starts_with(L"gbe") || rest.starts_with(L"gb/s") || rest.starts_with(L"gbit"))
            bps = static_cast<uint64_t>(value * 1e9 + 0.5);
        else if (rest.starts_with(L"mbps") || rest.starts_with(L"mb/s") || rest.starts_with(L"mbit"))
            bps = static_cast<uint64_t>(value * 1e6 + 0.5);
        if (bps > best)
            best = bps;
        i = j > i ? j - 1 : i;
    }
    if (best == 0 && t.find(L"gigabit") != std::wstring::npos)
        best = 1000000000ull;
    return best;
}

} // namespace md
