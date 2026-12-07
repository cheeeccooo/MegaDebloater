#include "platform/wifi.h"

#include <windows.h>
#include <wlanapi.h>

#include <format>

#pragma comment(lib, "wlanapi")

namespace md {

std::wstring wifi_standard_name(int phy)
{
    switch (phy) {
    case 4: return L"802.11a";
    case 5: return L"802.11b";
    case 6: return L"802.11g";
    case 7: return L"Wi-Fi 4 (802.11n)";
    case 8: return L"Wi-Fi 5 (802.11ac)";
    case 9: return L"802.11ad";
    case 10: return L"Wi-Fi 6 (802.11ax)";
    case 11: return L"Wi-Fi 7 (802.11be)";
    default: return L"sconosciuto";
    }
}

std::wstring wifi_band_name(unsigned long khz)
{
    if (khz == 0)
        return {};
    if (khz < 3000000)
        return L"2,4 GHz";
    if (khz < 5925000)
        return L"5 GHz";
    return L"6 GHz";
}

std::vector<WifiLink> read_wifi()
{
    std::vector<WifiLink> out;
    DWORD version = 0;
    HANDLE client = nullptr;
    if (WlanOpenHandle(2, nullptr, &version, &client) != ERROR_SUCCESS)
        return out;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (WlanEnumInterfaces(client, nullptr, &list) == ERROR_SUCCESS && list) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            const WLAN_INTERFACE_INFO& info = list->InterfaceInfo[i];
            WifiLink link;
            const GUID& g = info.InterfaceGuid;
            link.interface_guid = std::format(
                L"{{{:08X}-{:04X}-{:04X}-{:02X}{:02X}-{:02X}{:02X}{:02X}{:02X}{:02X}{:02X}}}", g.Data1, g.Data2, g.Data3,
                g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
            link.description = info.strInterfaceDescription;
            link.connected = info.isState == wlan_interface_state_connected;
            if (link.connected) {
                DWORD size = 0;
                PWLAN_CONNECTION_ATTRIBUTES conn = nullptr;
                if (WlanQueryInterface(client, &info.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &size,
                                       reinterpret_cast<void**>(&conn), nullptr) == ERROR_SUCCESS && conn) {
                    const auto& a = conn->wlanAssociationAttributes;
                    link.standard = wifi_standard_name(static_cast<int>(a.dot11PhyType));
                    link.rx_mbps = a.ulRxRate / 1000;
                    link.tx_mbps = a.ulTxRate / 1000;
                    PWLAN_BSS_LIST bss = nullptr;
                    DOT11_SSID ssid = a.dot11Ssid;
                    if (WlanGetNetworkBssList(client, &info.InterfaceGuid, &ssid, a.dot11BssType, TRUE, nullptr, &bss) == ERROR_SUCCESS && bss) {
                        for (DWORD b = 0; b < bss->dwNumberOfItems; ++b) {
                            if (memcmp(bss->wlanBssEntries[b].dot11Bssid, a.dot11Bssid, sizeof(a.dot11Bssid)) == 0) {
                                link.band = wifi_band_name(bss->wlanBssEntries[b].ulChCenterFrequency);
                                break;
                            }
                        }
                        WlanFreeMemory(bss);
                    }
                    WlanFreeMemory(conn);
                }
            }
            out.push_back(std::move(link));
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(client, nullptr);
    return out;
}

} // namespace md
