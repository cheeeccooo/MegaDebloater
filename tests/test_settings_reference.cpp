#include "core/tweaks/settings_reference.h"

#include <doctest/doctest.h>

#include <filesystem>

using namespace md;
using namespace md::tweaks;

namespace {

Catalog catalog()
{
    Catalog c;
    c.groups = { { L"start", L"start", L"Start", L"" } };
    auto item = [](const wchar_t* id, const wchar_t* title, uint32_t want) {
        Item it;
        it.id = id;
        it.title = title;
        it.group = L"start";
        Step s;
        s.op = { OpType::RegistryValue, L"HKCU", L"Software\\Test", id };
        s.value = Value::dword(want);
        it.steps = { s };
        return it;
    };
    c.items = { item(L"a", L"Voce A", 0), item(L"b", L"Voce B", 0), item(L"c", L"Voce C", 0), item(L"d", L"Voce D", 0) };
    Item future = item(L"z", L"Solo build future", 0);
    future.min_build = 99999;
    c.items.push_back(future);
    return c;
}

ItemState state(bool active, uint32_t value, bool readable = true)
{
    ItemState s;
    s.readable = readable;
    s.active = active;
    s.current = { Value::dword(value) };
    return s;
}

StartupEntry entry(const wchar_t* id, const wchar_t* name, bool enabled)
{
    StartupEntry e;
    e.id = id;
    e.name = name;
    e.enabled = enabled;
    return e;
}

} // namespace

TEST_CASE("settings reference: what changed since it was saved")
{
    const Catalog c = catalog();
    std::map<std::wstring, ItemState> before = { { L"a", state(true, 0) }, { L"b", state(false, 1) }, { L"c", state(false, 1) },
                                                 { L"d", state(true, 0) }, { L"z", state(true, 0) } };
    const auto ref = make_settings_reference(c, before, { entry(L"run|Steam", L"Steam", false), entry(L"run|Old", L"Old", true),
                                                          entry(L"run|Same", L"Same", true) },
                                             26200, 1000, L"Windows 11 Pro 25H2 (build 26200.1000)", L"0.1.0", 5);
    CHECK(ref.items.size() == 4);  // «z» is not for this build
    CHECK(ref.items[0].group == L"Start");
    CHECK(ref.items[0].values[0].value == L"0");

    // After an update: A was put back by Windows, B switched on, C's value changed while still off, D unreadable.
    std::map<std::wstring, ItemState> after = { { L"a", state(false, 1) }, { L"b", state(true, 0) }, { L"c", state(false, 2) },
                                                { L"d", state(false, 1, false) } };
    const auto now = make_settings_reference(c, after, { entry(L"run|Steam", L"Steam", true), entry(L"run|Same", L"Same", true),
                                                         entry(L"run|New", L"New", true) },
                                             26200, 1100, L"Windows 11 Pro 25H2 (build 26200.1100)", L"0.1.0", 9);
    const auto cmp = compare_settings(ref, now);
    CHECK(cmp.windows_changed);
    CHECK(cmp.windows_before == L"Windows 11 Pro 25H2 (build 26200.1000)");
    CHECK(cmp.compared == 3 + 3);
    REQUIRE(cmp.differences.size() == 6);
    CHECK(cmp.differences[0].kind == DiffKind::ItemLost);
    CHECK(cmp.differences[0].id == L"a");
    REQUIRE(cmp.differences[0].values.size() == 1);
    CHECK(cmp.differences[0].values[0].before == L"0");
    CHECK(cmp.differences[0].values[0].after == L"1");
    CHECK(cmp.differences[1].kind == DiffKind::StartupOn);
    CHECK(cmp.differences[2].kind == DiffKind::ItemGained);
    CHECK(cmp.differences[3].kind == DiffKind::ItemValues);
    CHECK(cmp.differences[3].id == L"c");
    CHECK(cmp.differences[4].kind == DiffKind::StartupNew);
    CHECK(cmp.differences[5].kind == DiffKind::StartupGone);

    const auto items = items_to_restore(cmp);
    CHECK(items.size() == 2);
    CHECK(items.at(L"a") == true);
    CHECK(items.at(L"b") == false);
    const auto startup = startup_to_restore(cmp);
    CHECK(startup.size() == 1);
    CHECK(startup.at(L"run|Steam") == false);

    // Same state: nothing.
    const auto same = compare_settings(ref, ref);
    CHECK(same.differences.empty());
    CHECK_FALSE(same.windows_changed);
}

TEST_CASE("settings reference: file round trip")
{
    const Catalog c = catalog();
    std::map<std::wstring, ItemState> states = { { L"a", state(true, 0) }, { L"b", state(false, 1) } };
    const auto ref = make_settings_reference(c, states, { entry(L"run|Steam", L"Steam", false) }, 26200, 1000, L"Windows 11 (build 26200.1000)",
                                             L"0.1.0", 123);
    std::wstring error;
    const auto back = settings_reference_from_json(settings_reference_to_json(ref), &error);
    REQUIRE(back);
    CHECK(back->saved_at == 123);
    CHECK(back->build == 26200);
    CHECK(back->revision == 1000);
    CHECK(back->items.size() == 2);
    CHECK(back->items[1].values[0].target == ref.items[1].values[0].target);
    CHECK(back->startup.size() == 1);
    CHECK(compare_settings(ref, *back).differences.empty());
    CHECK_FALSE(settings_reference_from_json("{\"format\":1}", &error));
    CHECK_FALSE(settings_reference_from_json("non json", &error));

    const auto dir = std::filesystem::temp_directory_path() / L"md_settings_ref_test";
    std::filesystem::create_directories(dir);
    const auto file = dir / kSettingsReferenceFileName;
    REQUIRE(save_settings_reference(file, ref, &error));
    CHECK(load_settings_reference(file, &error));
    std::filesystem::remove_all(dir);
    CHECK_FALSE(load_settings_reference(file, &error));
    CHECK(error.empty());  // missing is not an error
}
