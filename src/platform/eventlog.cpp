#include "platform/eventlog.h"

#include <windows.h>
#include <winevt.h>

#include <wil/resource.h>

#include <format>
#include <map>
#include <memory>

#pragma comment(lib, "wevtapi")

namespace md {
namespace {

// Finds attribute `name='value'` or name="value" inside a start tag.
std::wstring attribute(std::wstring_view tag, std::wstring_view name)
{
    size_t pos = 0;
    while ((pos = tag.find(name, pos)) != std::wstring_view::npos) {
        const bool boundary = pos == 0 || tag[pos - 1] == L' ' || tag[pos - 1] == L'\t' || tag[pos - 1] == L'\n';
        size_t eq = pos + name.size();
        while (eq < tag.size() && tag[eq] == L' ')
            ++eq;
        if (boundary && eq < tag.size() && tag[eq] == L'=') {
            size_t q = eq + 1;
            while (q < tag.size() && tag[q] == L' ')
                ++q;
            if (q < tag.size() && (tag[q] == L'\'' || tag[q] == L'"')) {
                const wchar_t quote = tag[q];
                const size_t end = tag.find(quote, q + 1);
                if (end != std::wstring_view::npos)
                    return std::wstring(tag.substr(q + 1, end - q - 1));
            }
        }
        pos += name.size();
    }
    return {};
}

std::wstring unescape(std::wstring_view s)
{
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != L'&') {
            out += s[i];
            continue;
        }
        const size_t semi = s.find(L';', i);
        if (semi == std::wstring_view::npos) {
            out += s[i];
            continue;
        }
        const std::wstring_view ent = s.substr(i + 1, semi - i - 1);
        if (ent == L"lt") out += L'<';
        else if (ent == L"gt") out += L'>';
        else if (ent == L"amp") out += L'&';
        else if (ent == L"quot") out += L'"';
        else if (ent == L"apos") out += L'\'';
        else if (!ent.empty() && ent[0] == L'#') {
            const bool hex = ent.size() > 1 && (ent[1] == L'x' || ent[1] == L'X');
            const std::wstring digits(ent.substr(hex ? 2 : 1));
            const unsigned long cp = std::wcstoul(digits.c_str(), nullptr, hex ? 16 : 10);
            if (cp > 0 && cp < 0x10000)
                out += static_cast<wchar_t>(cp);
        } else {
            out.append(s.substr(i, semi - i + 1));
        }
        i = semi;
    }
    return out;
}

// Start tag text (without '<' and '>') of the first element named `name`, starting at `from`.
std::wstring_view find_tag(std::wstring_view xml, std::wstring_view name, size_t from, size_t* tag_end)
{
    size_t pos = from;
    while ((pos = xml.find(L'<', pos)) != std::wstring_view::npos) {
        const size_t name_start = pos + 1;
        if (xml.compare(name_start, name.size(), name) == 0) {
            const size_t after = name_start + name.size();
            if (after < xml.size() && (xml[after] == L' ' || xml[after] == L'>' || xml[after] == L'/' || xml[after] == L'\t' || xml[after] == L'\n')) {
                const size_t close = xml.find(L'>', after);
                if (close == std::wstring_view::npos)
                    return {};
                if (tag_end)
                    *tag_end = close + 1;
                return xml.substr(name_start, close - name_start);
            }
        }
        ++pos;
    }
    return {};
}

std::wstring element_text(std::wstring_view xml, std::wstring_view name)
{
    size_t end = 0;
    const std::wstring_view tag = find_tag(xml, name, 0, &end);
    if (tag.empty() || tag.back() == L'/')
        return {};
    const size_t close = xml.find(L'<', end);
    if (close == std::wstring_view::npos)
        return {};
    return unescape(xml.substr(end, close - end));
}

std::wstring format_message(EVT_HANDLE event, const std::wstring& provider,
                            std::map<std::wstring, EVT_HANDLE>& publishers)
{
    auto it = publishers.find(provider);
    if (it == publishers.end())
        it = publishers.emplace(provider, EvtOpenPublisherMetadata(nullptr, provider.c_str(), nullptr, 0, 0)).first;
    if (!it->second)
        return {};
    DWORD used = 0;
    EvtFormatMessage(it->second, event, 0, 0, nullptr, EvtFormatMessageEvent, 0, nullptr, &used);
    if (used == 0)
        return {};
    std::wstring text(used, L'\0');
    if (!EvtFormatMessage(it->second, event, 0, 0, nullptr, EvtFormatMessageEvent, used, text.data(), &used))
        return {};
    while (!text.empty() && (text.back() == L'\0' || text.back() == L'\r' || text.back() == L'\n' || text.back() == L' '))
        text.pop_back();
    return text;
}

} // namespace

std::wstring RawEvent::value(std::wstring_view name) const
{
    for (const auto& [k, v] : data)
        if (k == name)
            return v;
    return {};
}

int64_t parse_event_time(std::wstring_view iso)
{
    // yyyy-mm-ddThh:mm:ss[.fffffff]Z
    if (iso.size() < 19)
        return 0;
    auto num = [&](size_t pos, size_t len) -> int {
        int v = 0;
        for (size_t i = pos; i < pos + len; ++i) {
            if (iso[i] < L'0' || iso[i] > L'9')
                return -1;
            v = v * 10 + (iso[i] - L'0');
        }
        return v;
    };
    SYSTEMTIME st{};
    const int y = num(0, 4), mo = num(5, 2), d = num(8, 2), h = num(11, 2), mi = num(14, 2), s = num(17, 2);
    if (y < 0 || mo < 0 || d < 0 || h < 0 || mi < 0 || s < 0)
        return 0;
    st.wYear = static_cast<WORD>(y);
    st.wMonth = static_cast<WORD>(mo);
    st.wDay = static_cast<WORD>(d);
    st.wHour = static_cast<WORD>(h);
    st.wMinute = static_cast<WORD>(mi);
    st.wSecond = static_cast<WORD>(s);
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft))
        return 0;
    int64_t ticks = (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    if (iso.size() > 20 && iso[19] == L'.') {
        int64_t frac = 0;
        int digits = 0;
        for (size_t i = 20; i < iso.size() && digits < 7 && iso[i] >= L'0' && iso[i] <= L'9'; ++i, ++digits)
            frac = frac * 10 + (iso[i] - L'0');
        while (digits++ < 7)
            frac *= 10;
        ticks += frac;
    }
    return ticks;
}

RawEvent parse_event_xml(std::wstring_view xml)
{
    RawEvent e;
    const std::wstring_view provider = find_tag(xml, L"Provider", 0, nullptr);
    e.provider = attribute(provider, L"Name");
    e.source = attribute(provider, L"EventSourceName");
    e.id = static_cast<uint32_t>(std::wcstoul(element_text(xml, L"EventID").c_str(), nullptr, 10));
    e.level = static_cast<uint8_t>(std::wcstoul(element_text(xml, L"Level").c_str(), nullptr, 10));
    e.channel = element_text(xml, L"Channel");
    e.time = parse_event_time(attribute(find_tag(xml, L"TimeCreated", 0, nullptr), L"SystemTime"));

    // <EventData><Data Name='x'>v</Data>... or <UserData> with arbitrary children: only EventData is read.
    size_t pos = 0;
    size_t section_end = xml.find(L"</EventData>");
    if (section_end == std::wstring_view::npos)
        section_end = xml.size();
    size_t start = 0;
    if (find_tag(xml, L"EventData", 0, &start).empty())
        return e;
    pos = start;
    while (pos < section_end) {
        size_t tag_end = 0;
        const std::wstring_view tag = find_tag(xml, L"Data", pos, &tag_end);
        if (tag.empty() || tag_end > section_end + 1)
            break;
        std::wstring value;
        if (tag.back() != L'/') {
            const size_t close = xml.find(L"</Data>", tag_end);
            if (close == std::wstring_view::npos)
                break;
            value = unescape(xml.substr(tag_end, close - tag_end));
            pos = close + 7;
        } else {
            pos = tag_end;
        }
        e.data.emplace_back(attribute(tag, L"Name"), std::move(value));
    }
    return e;
}

EventQueryResult query_events(const std::wstring& channel, int days, size_t max_events, size_t max_messages_per_kind)
{
    EventQueryResult result;
    const unsigned long long ms = static_cast<unsigned long long>(days) * 24ull * 3600ull * 1000ull;
    const std::wstring xpath = std::format(
        L"*[System[(Level=1 or Level=2 or Level=3) and TimeCreated[timediff(@SystemTime) <= {}]]]", ms);

    wil::unique_evt_handle query(EvtQuery(nullptr, channel.c_str(), xpath.c_str(), EvtQueryChannelPath | EvtQueryReverseDirection));
    if (!query) {
        result.error = GetLastError();
        return result;
    }

    std::map<std::wstring, EVT_HANDLE> publishers;
    std::map<std::wstring, size_t> formatted;
    std::wstring buffer(16384, L'\0');
    EVT_HANDLE batch[64];
    for (;;) {
        DWORD returned = 0;
        if (!EvtNext(query.get(), ARRAYSIZE(batch), batch, 5000, 0, &returned)) {
            const DWORD err = GetLastError();
            if (err != ERROR_NO_MORE_ITEMS)
                result.error = err;
            break;
        }
        for (DWORD i = 0; i < returned; ++i) {
            wil::unique_evt_handle ev(batch[i]);
            if (result.events.size() >= max_events) {
                result.truncated = true;
                continue;
            }
            DWORD used = 0, props = 0;
            if (!EvtRender(nullptr, ev.get(), EvtRenderEventXml, static_cast<DWORD>(buffer.size() * sizeof(wchar_t)),
                           buffer.data(), &used, &props)) {
                if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
                    continue;
                buffer.resize(used / sizeof(wchar_t) + 1);
                if (!EvtRender(nullptr, ev.get(), EvtRenderEventXml, static_cast<DWORD>(buffer.size() * sizeof(wchar_t)),
                               buffer.data(), &used, &props))
                    continue;
            }
            RawEvent e = parse_event_xml(std::wstring_view(buffer.data(), used / sizeof(wchar_t)));
            if (e.channel.empty())
                e.channel = channel;
            const std::wstring kind = e.provider + L"#" + std::to_wstring(e.id);
            if (formatted[kind]++ < max_messages_per_kind)
                e.message = format_message(ev.get(), e.provider, publishers);
            result.events.push_back(std::move(e));
        }
        if (result.truncated)
            break;
    }
    for (auto& [name, handle] : publishers)
        if (handle)
            EvtClose(handle);
    return result;
}

} // namespace md
