#include "platform/tasks.h"

#include <windows.h>
#include <comdef.h>
#include <taskschd.h>

#include <wil/com.h>
#include <wil/resource.h>

#include <format>

namespace md {
namespace {

wil::com_ptr_nothrow<IRegisteredTask> find_task(const std::wstring& path, bool* missing, std::wstring* error)
{
    *missing = false;
    wil::com_ptr_nothrow<ITaskService> service;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service));
    if (SUCCEEDED(hr))
        hr = service->Connect(VARIANT{}, VARIANT{}, VARIANT{}, VARIANT{});
    if (FAILED(hr)) {
        if (error)
            *error = std::format(L"Utilità di pianificazione non disponibile (0x{:08X})", static_cast<uint32_t>(hr));
        return nullptr;
    }
    const size_t slash = path.find_last_of(L'\\');
    const std::wstring folder_path = slash == 0 ? L"\\" : path.substr(0, slash);
    const std::wstring name = path.substr(slash + 1);
    wil::com_ptr_nothrow<ITaskFolder> folder;
    wil::unique_bstr fp(SysAllocString(folder_path.c_str()));
    hr = service->GetFolder(fp.get(), &folder);
    wil::com_ptr_nothrow<IRegisteredTask> task;
    if (SUCCEEDED(hr)) {
        wil::unique_bstr n(SysAllocString(name.c_str()));
        hr = folder->GetTask(n.get(), &task);
    }
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
        *missing = true;
        return nullptr;
    }
    if (FAILED(hr) && error)
        *error = std::format(L"attività non leggibile (0x{:08X})", static_cast<uint32_t>(hr));
    return task;
}

} // namespace

std::optional<std::wstring> scheduled_task_state(const std::wstring& path, std::wstring* error)
{
    bool missing = false;
    const auto task = find_task(path, &missing, error);
    if (missing)
        return std::wstring(L"missing");
    if (!task)
        return std::nullopt;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled))) {
        if (error)
            *error = L"stato dell'attività non leggibile";
        return std::nullopt;
    }
    return std::wstring(enabled ? L"enabled" : L"disabled");
}

bool set_scheduled_task_enabled(const std::wstring& path, bool enabled, std::wstring* error)
{
    bool missing = false;
    const auto task = find_task(path, &missing, error);
    if (missing)
        return true;
    if (!task)
        return false;
    const HRESULT hr = task->put_Enabled(enabled ? VARIANT_TRUE : VARIANT_FALSE);
    if (FAILED(hr) && error)
        *error = std::format(L"attività non cambiata (0x{:08X})", static_cast<uint32_t>(hr));
    return SUCCEEDED(hr);
}

} // namespace md
