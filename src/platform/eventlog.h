#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace md {

struct RawEvent {
    std::wstring channel;        // "System", "Application"
    std::wstring provider;       // Provider Name, e.g. "Microsoft-Windows-Kernel-Power"
    std::wstring source;         // EventSourceName, e.g. "BugCheck" (may be empty)
    uint32_t id = 0;
    uint8_t level = 0;           // 1 critical, 2 error, 3 warning, 4 information
    int64_t time = 0;            // UTC, 100 ns since 1601 (FILETIME)
    std::vector<std::pair<std::wstring, std::wstring>> data; // EventData; unnamed items have an empty name
    std::wstring message;        // formatted text in the language of Windows (may be empty)

    // Value of a named data item, "" if missing.
    std::wstring value(std::wstring_view name) const;
};

// Parses the XML produced by EvtRender(EvtRenderEventXml). Pure, for tests.
RawEvent parse_event_xml(std::wstring_view xml);

// "2026-12-06T13:05:01.1234567Z" -> FILETIME ticks; 0 if malformed.
int64_t parse_event_time(std::wstring_view iso);

struct EventQueryResult {
    std::vector<RawEvent> events;
    unsigned long error = 0;     // Win32 error (e.g. access denied), 0 if fine
    bool truncated = false;      // more than max_events matched
};

// Critical, error and warning events of the last `days` days, newest first.
// Messages are formatted for the first `max_messages_per_kind` events of each provider+id.
EventQueryResult query_events(const std::wstring& channel, int days, size_t max_events = 5000,
                              size_t max_messages_per_kind = 8);

} // namespace md
