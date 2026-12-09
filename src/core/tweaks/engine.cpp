#include "core/tweaks/engine.h"

#include <algorithm>
#include <format>

namespace md::tweaks {
namespace {

constexpr const wchar_t* kDisplayVersionPlaceholder = L"%DisplayVersion%";

std::wstring decode(const std::vector<uint8_t>& data)
{
    std::wstring s(data.size() / 2, L'\0');
    for (size_t i = 0; i < s.size(); ++i)
        s[i] = static_cast<wchar_t>(data[2 * i] | (data[2 * i + 1] << 8));
    return s;
}

bool is_registry(OpType t)
{
    return t == OpType::RegistryValue || t == OpType::RegistryKey;
}

// Same state, as far as the engine is concerned: for non-registry kinds only the text counts.
bool same(const Op& op, const Value& a, const Value& b)
{
    if (is_registry(op.type)) {
        if (a.present != b.present)
            return false;
        if (!a.present || op.type == OpType::RegistryKey)
            return true;
        return a.reg_type == b.reg_type && a.data == b.data;
    }
    return a.text == b.text;
}

// Registry keys that do not exist along the path of `key` (outermost first), the key itself included.
std::vector<std::wstring> missing_keys(Backend& b, const std::wstring& hive, const std::wstring& key)
{
    std::vector<std::wstring> prefixes;
    for (size_t pos = key.find(L'\\'); ; pos = key.find(L'\\', pos + 1)) {
        prefixes.push_back(pos == std::wstring::npos ? key : key.substr(0, pos));
        if (pos == std::wstring::npos)
            break;
    }
    std::vector<std::wstring> missing;
    for (const auto& p : prefixes) {
        if (missing.empty() && b.key_exists(hive, p))
            continue;
        missing.push_back(p);
    }
    return missing;
}

// Removes the keys the app created, deepest first, as long as they are empty. A key that is not
// empty holds something else now: it stays, and that is not a failure.
void remove_created_keys(Backend& b, const std::wstring& hive, const std::vector<std::wstring>& created)
{
    for (auto it = created.rbegin(); it != created.rend(); ++it) {
        if (!b.key_exists(hive, *it))
            continue;
        std::wstring ignored;
        if (!b.write(Op{ OpType::RegistryKey, hive, *it, L"" }, Value::absent(), &ignored))
            break;  // not empty: its parents are not empty either
    }
}

// Puts back the `before` state of each change, newest first, and removes the registry keys the
// app created when they are empty again. Returns one line per value that could not be put back.
std::vector<std::wstring> roll_back(Backend& b, const std::vector<Change>& changes)
{
    std::vector<std::wstring> problems;
    for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
        const Change& c = *it;
        std::wstring error;
        const auto now = b.read(c.op, &error);
        if (!now) {
            problems.push_back(describe_target(c.op) + L": non si legge (" + error + L")");
            continue;
        }
        if (!same(c.op, *now, c.before)) {
            if (!b.write(c.op, c.before, &error)) {
                problems.push_back(describe_target(c.op) + L": " + error);
                continue;
            }
            const auto check = b.read(c.op, &error);
            if (!check || !same(c.op, *check, c.before)) {
                problems.push_back(describe_target(c.op) + L": dopo il ripristino il valore non è quello di prima");
                continue;
            }
        }
        if (is_registry(c.op.type) && !c.created_keys.empty())
            remove_created_keys(b, c.op.hive, c.created_keys);
    }
    return problems;
}

} // namespace

std::optional<Value> resolve_value(Backend& b, const Value& v, std::wstring* error)
{
    if (!v.present || (v.reg_type != kRegSz && v.reg_type != kRegExpandSz))
        return v;
    std::wstring s = decode(v.data);
    const size_t at = s.find(kDisplayVersionPlaceholder);
    if (at == std::wstring::npos)
        return v;
    std::wstring why;
    const auto dv = b.read(Op{ OpType::RegistryValue, L"HKLM", L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion" }, &why);
    if (!dv || !dv->present || (dv->reg_type != kRegSz && dv->reg_type != kRegExpandSz)) {
        if (error)
            *error = L"non trovo la versione di Windows in uso (DisplayVersion)" + (why.empty() ? L"" : L": " + why);
        return std::nullopt;
    }
    std::wstring version = decode(dv->data);
    while (!version.empty() && version.back() == L'\0')
        version.pop_back();
    s.replace(at, std::wcslen(kDisplayVersionPlaceholder), version);
    return Value::string(s, v.reg_type == kRegExpandSz);
}

ItemState read_state(Backend& b, const std::vector<Step>& steps)
{
    ItemState st;
    st.active = !steps.empty();
    for (const auto& step : steps) {
        std::wstring error;
        const auto desired = resolve_value(b, step.value, &error);
        const auto cur = desired ? b.read(step.op, &error) : std::nullopt;
        st.current.push_back(cur);
        if (!cur) {
            st.steps.push_back(StepState::Unreadable);
            st.readable = false;
            st.active = false;
            if (st.error.empty())
                st.error = error;
            continue;
        }
        const bool match = same(step.op, *cur, *desired)
            || std::any_of(step.also_matches.begin(), step.also_matches.end(),
                           [&](const Value& alt) { return same(step.op, *cur, alt); });
        st.steps.push_back(match ? StepState::Matches : StepState::Differs);
        if (!match)
            st.active = false;
    }
    const bool any_match = std::find(st.steps.begin(), st.steps.end(), StepState::Matches) != st.steps.end();
    st.partial = st.readable && !st.active && any_match;
    return st;
}

ApplyResult apply_steps(Backend& b, const std::wstring& item_id, const std::wstring& item_title, const std::vector<Step>& steps)
{
    ApplyResult r;
    auto fail = [&](std::wstring why) {
        r.ok = false;
        r.error = std::move(why);
        if (!r.changes.empty()) {
            const auto problems = roll_back(b, r.changes);
            r.rollback_ok = problems.empty();
            for (const auto& p : problems)
                r.error += L" Rimesso com'era non riuscito: " + p;
        }
        r.changes.clear();
        return r;
    };

    for (const auto& step : steps) {
        std::wstring error;
        const auto desired = resolve_value(b, step.value, &error);
        if (!desired)
            return fail(describe_target(step.op) + L": " + error);
        const auto before = b.read(step.op, &error);
        if (!before)
            return fail(describe_target(step.op) + L": non riesco a leggere il valore attuale (" + error + L")");
        if (same(step.op, *before, *desired)) {
            ++r.already;
            continue;
        }
        Change c{ item_id, item_title, step.op, *before, *desired, {} };
        if (is_registry(step.op.type) && desired->present) {
            c.created_keys = missing_keys(b, step.op.hive, step.op.key);
            // A registry key op creates the key itself: its absence is already in `before`.
            if (step.op.type == OpType::RegistryKey && !c.created_keys.empty() && c.created_keys.back() == step.op.key)
                c.created_keys.pop_back();
        }
        if (!b.write(step.op, *desired, &error)) {
            // Nothing written for this step, but a key path may have been created: record it so it is removed.
            if (!c.created_keys.empty())
                remove_created_keys(b, step.op.hive, c.created_keys);
            return fail(describe_target(step.op) + L": " + error);
        }
        r.changes.push_back(c);
        const auto after = b.read(step.op, &error);
        const bool equivalent = after && std::any_of(step.also_matches.begin(), step.also_matches.end(),
                                                     [&](const Value& alt) { return same(step.op, *after, alt); });
        if (!after || (!same(step.op, *after, *desired) && !equivalent))
            return fail(describe_target(step.op) + L": dopo la modifica il valore non è quello atteso" +
                        (after ? L" (" + describe_value(step.op, *after) + L")" : L""));
    }
    return r;
}

} // namespace md::tweaks
