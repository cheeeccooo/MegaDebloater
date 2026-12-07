#pragma once

namespace md {

// Status of a check or of a group of events. The UI maps it to the dot colour.
enum class Status {
    Ok,         // green: a posto / innocuo
    Attention,  // orange: da sistemare / da guardare
    Warning,    // yellow: avviso, lower priority than Attention (e.g. a missing optional driver)
    Info,       // grey: informativo
    Unknown,    // grey, hollow: non letto (e.g. needs administrator rights)
};

inline const wchar_t* status_word(Status s)
{
    switch (s) {
    case Status::Ok: return L"a posto";
    case Status::Attention: return L"da sistemare";
    case Status::Warning: return L"avviso";
    case Status::Info: return L"informativo";
    default: return L"non letto";
    }
}

// Sort order: what needs attention first.
inline int status_rank(Status s)
{
    switch (s) {
    case Status::Attention: return 0;
    case Status::Warning: return 1;
    case Status::Info: return 2;
    case Status::Unknown: return 3;
    default: return 4;
    }
}

} // namespace md
