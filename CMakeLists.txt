cmake_minimum_required(VERSION 3.28)

project(MegaDebloater
    VERSION 0.1.0
    DESCRIPTION "Tiene Windows pulito, senza bloat e configurato bene"
    LANGUAGES CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "MegaDebloater is built with MSVC (Build Tools for Visual Studio).")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "MegaDebloater is x64 only: use the x64 developer environment.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The programs go to build/Release or build/Debug, away from the CMake trees (build/cmake/<config>).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/build/${CMAKE_BUILD_TYPE})
# Static CRT: a single exe with no runtime to install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Settings shared by every target of the project.
add_library(md_options INTERFACE)
target_compile_options(md_options INTERFACE /permissive- /utf-8 /W4 /EHsc /Zc:__cplusplus /Zc:preprocessor)
target_compile_definitions(md_options INTERFACE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A00000C)

# ---------------------------------------------------------------- third party
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_win32.cpp
    third_party/imgui/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui SYSTEM PUBLIC third_party/imgui third_party/imgui/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEMO_WINDOWS)
target_compile_options(imgui PRIVATE /utf-8 /W0)

add_library(third_party_headers INTERFACE)
target_include_directories(third_party_headers SYSTEM INTERFACE
    third_party/wil/include
    third_party/nlohmann_json/include)

# ---------------------------------------------------------------- version
configure_file(src/app/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/app/version.h @ONLY)
set(MD_ICON_PATH ${CMAKE_CURRENT_SOURCE_DIR}/res/app.ico)
set(MD_CATALOG_PATH ${CMAKE_CURRENT_SOURCE_DIR}/data/catalog.json)
configure_file(res/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc @ONLY)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc PROPERTIES OBJECT_DEPENDS ${MD_CATALOG_PATH})

# ---------------------------------------------------------------- core (no UI, unit-tested)
add_library(md_core STATIC
    src/core/cmdline.cpp
    src/core/checks.cpp
    src/core/claude.cpp
    src/core/cleanup.cpp
    src/core/collect.cpp
    src/core/data_dir.cpp
    src/core/format.cpp
    src/core/health.cpp
    src/core/monitor.cpp
    src/core/monitor_history.cpp
    src/core/log.cpp
    src/core/mail/analysis.cpp
    src/core/mail/guide.cpp
    src/core/mail/imap.cpp
    src/core/mail/store.cpp
    src/core/nvidia.cpp
    src/core/programs.cpp
    src/core/reference.cpp
    src/core/report.cpp
    src/core/settings_link.cpp
    src/core/settings.cpp
    src/core/snapshot.cpp
    src/core/space_tree.cpp
    src/core/space.cpp
    src/core/tweaks/catalog.cpp
    src/core/tweaks/engine.cpp
    src/core/tweaks/model.cpp
    src/core/tweaks/restore_point.cpp
    src/core/tweaks/restore_file.cpp
    src/core/tweaks/settings_reference.cpp
    src/core/tweaks/setup_actions.cpp
    src/core/tweaks/startup.cpp
    src/core/winget.cpp
    src/platform/console.cpp
    src/platform/app_settings.cpp
    src/platform/change_watch.cpp
    src/platform/claude.cpp
    src/platform/crypto.cpp
    src/platform/desktop_apps.cpp
    src/platform/devices.cpp
    src/platform/display.cpp
    src/platform/elevation.cpp
    src/platform/eventlog.cpp
    src/platform/fileops.cpp
    src/platform/http.cpp
    src/platform/tls.cpp
    src/platform/power.cpp
    src/platform/proc_list.cpp
    src/platform/process.cpp
    src/platform/programs.cpp
    src/platform/registry.cpp
    src/platform/restore.cpp
    src/platform/services.cpp
    src/platform/space_scan.cpp
    src/platform/startup.cpp
    src/platform/strings.cpp
    src/platform/system.cpp
    src/platform/system_ops.cpp
    src/platform/tasks.cpp
    src/platform/wifi.cpp
    src/platform/winget.cpp
    src/platform/wmi.cpp)
target_include_directories(md_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(md_core PUBLIC md_options third_party_headers advapi32 shell32 ole32 user32 winhttp ws2_32 bcrypt crypt32 oleaut32 uuid version shlwapi windowsapp iphlpapi taskschd dwmapi wintrust)

# ---------------------------------------------------------------- app
add_executable(MegaDebloater WIN32
    src/main.cpp
    src/ui/analysis_runner.cpp
    src/ui/app_shell.cpp
    src/ui/cleanup_runner.cpp
    src/ui/fonts.cpp
    src/ui/mail_runner.cpp
    src/ui/main_window.cpp
    src/ui/page_claude.cpp
    src/ui/page_cleanup.cpp
    src/ui/page_health.cpp
    src/ui/monitor_runner.cpp
    src/ui/page_mail.cpp
    src/ui/page_monitor.cpp
    src/ui/page_overview.cpp
    src/ui/page_programs.cpp
    src/ui/programs_runner.cpp
    src/ui/page_settings_reference.cpp
    src/ui/page_setup.cpp
    src/ui/page_space.cpp
    src/ui/space_runner.cpp
    src/ui/page_debloat.cpp
    src/ui/page_tweaks.cpp
    src/ui/screenshot.cpp
    src/ui/theme.cpp
    src/ui/tweak_runner.cpp
    src/ui/widgets.cpp
    res/app.manifest
    ${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc)
target_link_libraries(MegaDebloater PRIVATE md_core imgui d3d11 dxgi dwmapi)

# ---------------------------------------------------------------- tests
enable_testing()
add_executable(MegaDebloater_tests
    tests/test_main.cpp
    tests/test_app_settings.cpp
    tests/test_checks.cpp
    tests/test_claude.cpp
    tests/test_cleanup.cpp
    tests/test_cmdline.cpp
    tests/test_data_dir.cpp
    tests/test_debloat_extra.cpp
    tests/test_fileops.cpp
    tests/test_health.cpp
    tests/test_log.cpp
    tests/test_mail.cpp
    tests/test_monitor.cpp
    tests/test_programs.cpp
    tests/test_settings_reference.cpp
    tests/test_space_tree.cpp
    tests/test_strings.cpp
    tests/test_tweaks.cpp
    tests/test_winget.cpp)
target_include_directories(MegaDebloater_tests SYSTEM PRIVATE third_party/doctest/include)
target_link_libraries(MegaDebloater_tests PRIVATE md_core)
target_compile_definitions(MegaDebloater_tests PRIVATE MD_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME unit COMMAND MegaDebloater_tests)
