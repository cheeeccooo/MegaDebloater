#include "platform/services.h"

#include <windows.h>

#include <wil/resource.h>

#include <thread>

#pragma comment(lib, "advapi32.lib")

namespace md {
namespace {

using unique_sc = wil::unique_any<SC_HANDLE, decltype(&CloseServiceHandle), CloseServiceHandle>;

ServiceState state_of(DWORD s)
{
    switch (s) {
    case SERVICE_STOPPED:
        return ServiceState::Stopped;
    case SERVICE_RUNNING:
        return ServiceState::Running;
    default:
        return ServiceState::Pending;
    }
}

unique_sc open(const wchar_t* name, DWORD access, unsigned long* error)
{
    unique_sc scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        if (error)
            *error = GetLastError();
        return {};
    }
    unique_sc svc(OpenServiceW(scm.get(), name, access));
    if (!svc && error)
        *error = GetLastError();
    return svc;
}

bool wait_for(SC_HANDLE svc, DWORD wanted, unsigned long timeout_ms, unsigned long* error)
{
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        SERVICE_STATUS_PROCESS sp{};
        DWORD needed = 0;
        if (!QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*>(&sp), sizeof(sp), &needed)) {
            if (error)
                *error = GetLastError();
            return false;
        }
        if (sp.dwCurrentState == wanted)
            return true;
        if (GetTickCount64() >= deadline) {
            if (error)
                *error = ERROR_SERVICE_REQUEST_TIMEOUT;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

} // namespace

ServiceState query_service(const wchar_t* name, unsigned long* error)
{
    unique_sc svc = open(name, SERVICE_QUERY_STATUS, error);
    if (!svc)
        return ServiceState::Unknown;
    SERVICE_STATUS_PROCESS sp{};
    DWORD needed = 0;
    if (!QueryServiceStatusEx(svc.get(), SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*>(&sp), sizeof(sp), &needed)) {
        if (error)
            *error = GetLastError();
        return ServiceState::Unknown;
    }
    return state_of(sp.dwCurrentState);
}

bool stop_service(const wchar_t* name, unsigned long timeout_ms, unsigned long* error)
{
    unique_sc svc = open(name, SERVICE_STOP | SERVICE_QUERY_STATUS, error);
    if (!svc)
        return false;
    SERVICE_STATUS status{};
    if (!ControlService(svc.get(), SERVICE_CONTROL_STOP, &status)) {
        const DWORD e = GetLastError();
        if (e != ERROR_SERVICE_NOT_ACTIVE && e != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
            if (error)
                *error = e;
            return false;
        }
    }
    return wait_for(svc.get(), SERVICE_STOPPED, timeout_ms, error);
}

bool start_service(const wchar_t* name, unsigned long timeout_ms, unsigned long* error)
{
    unique_sc svc = open(name, SERVICE_START | SERVICE_QUERY_STATUS, error);
    if (!svc)
        return false;
    if (!StartServiceW(svc.get(), 0, nullptr)) {
        const DWORD e = GetLastError();
        if (e != ERROR_SERVICE_ALREADY_RUNNING) {
            if (error)
                *error = e;
            return false;
        }
    }
    return wait_for(svc.get(), SERVICE_RUNNING, timeout_ms, error);
}

} // namespace md
