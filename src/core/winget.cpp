#include "core/winget.h"

#include <algorithm>

namespace md {
namespace {

// Lines as shown on screen: text rewritten after a '\r' replaces what came before it.
std::vector<std::wstring> screen_lines(const std::wstring& output)
{
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= output.size()) {
        size_t end = output.find(L'\n', start);
        if (end == std::wstring::npos)
            end = output.size();
        std::wstring line = output.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && line.back() == L'\r')
            line.pop_back();
        const size_t cr = line.rfind(L'\r');
        if (cr != std::wstring::npos)
            line = line.substr(cr + 1);
        lines.push_back(std::move(line));
    }
    return lines;
}

std::wstring trim(std::wstring s)
{
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t'))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == L' ' || s[i] == L'\t'))
        ++i;
    return s.substr(i);
}

bool dashes(const std::wstring& line)
{
    const std::wstring t = trim(line);
    return t.size() >= 10 && std::all_of(t.begin(), t.end(), [](wchar_t c) { return c == L'-'; });
}

// Start of each word of the header.
std::vector<size_t> column_starts(const std::wstring& header)
{
    std::vector<size_t> starts;
    for (size_t i = 0; i < header.size(); ++i)
        if (header[i] != L' ' && (i == 0 || header[i - 1] == L' '))
            starts.push_back(i);
    return starts;
}

std::wstring field(const std::wstring& line, size_t from, size_t to)
{
    if (from >= line.size())
        return {};
    return trim(line.substr(from, to == std::wstring::npos ? std::wstring::npos : to - from));
}

} // namespace

std::vector<WingetUpgrade> parse_winget_upgrade(const std::wstring& output)
{
    std::vector<WingetUpgrade> out;
    const auto lines = screen_lines(output);
    size_t sep = 0;
    while (sep < lines.size() && !dashes(lines[sep]))
        ++sep;
    if (sep == 0 || sep >= lines.size())
        return out;
    // Spinner characters may sit before the header on the same line: the header is the part
    // that lines up with the dashes.
    std::wstring header = lines[sep - 1];
    const size_t dash_start = lines[sep].find(L'-');
    if (dash_start > 0 && dash_start < header.size())
        header = std::wstring(dash_start, L' ') + header.substr(dash_start);
    const auto starts = column_starts(header);
    if (starts.size() < 4)
        return out;
    const size_t offset = starts[0];
    for (size_t i = sep + 1; i < lines.size(); ++i) {
        const std::wstring& line = lines[i];
        if (trim(line).empty())
            break;
        if (line.size() <= starts[3])  // the summary ("2 upgrades available.") is shorter than a row
            break;
        // In a row every column is padded: a space just before each one.
        bool aligned = true;
        for (size_t k = 1; k < starts.size() && starts[k] < line.size(); ++k)
            aligned = aligned && line[starts[k] - 1] == L' ';
        if (!aligned)
            break;
        WingetUpgrade u;
        u.name = field(line, offset, starts[1]);
        u.id = field(line, starts[1], starts[2]);
        u.version = field(line, starts[2], starts[3]);
        u.available = field(line, starts[3], starts.size() > 4 ? starts[4] : std::wstring::npos);
        if (starts.size() > 4)
            u.source = field(line, starts[4], std::wstring::npos);
        if (u.id.empty() || u.id.find(L' ') != std::wstring::npos || u.available.empty())
            break;
        u.id_truncated = !u.id.empty() && u.id.back() == L'…';
        out.push_back(std::move(u));
    }
    return out;
}

std::wstring winget_list_arguments()
{
    return L"upgrade --accept-source-agreements --disable-interactivity";
}

std::wstring winget_upgrade_arguments(const std::wstring& id)
{
    return L"upgrade --id \"" + id + L"\" --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity";
}

std::vector<std::wstring> parse_winget_sources(const std::wstring& output)
{
    std::vector<std::wstring> out;
    const auto lines = screen_lines(output);
    size_t i = 0;
    while (i < lines.size() && !dashes(lines[i]))
        ++i;
    for (++i; i < lines.size(); ++i) {
        const std::wstring t = trim(lines[i]);
        if (t.empty())
            break;
        const size_t sp = t.find(L' ');
        out.push_back(sp == std::wstring::npos ? t : t.substr(0, sp));
    }
    return out;
}

std::wstring winget_source_add_arguments(const std::wstring& name)
{
    return L"source add --name " + name + L" --arg " + std::wstring(kMsstoreUrl) +
           L" --type Microsoft.Rest --accept-source-agreements --disable-interactivity";
}

std::wstring winget_source_remove_arguments(const std::wstring& name)
{
    return L"source remove --name " + name + L" --disable-interactivity";
}

std::wstring winget_message(const std::wstring& output)
{
    std::wstring best;
    for (const auto& raw : screen_lines(output)) {
        const std::wstring line = trim(raw);
        if (line.empty() || line.size() < 4)
            continue;
        // Progress bars and spinners.
        if (std::all_of(line.begin(), line.end(), [](wchar_t c) { return c == L'-' || c == L'\\' || c == L'|' || c == L'/' || c == L' '; }))
            continue;
        if (line.find(L'█') != std::wstring::npos || line.find(L'▒') != std::wstring::npos)
            continue;
        best = line;
    }
    return best;
}

} // namespace md
