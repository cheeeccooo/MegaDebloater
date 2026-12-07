#pragma once

#include <string>
#include <vector>

namespace md {

struct WifiLink {
    std::wstring interface_guid;   // "{...}", matches MSFT_NetAdapter.InterfaceGuid
    std::wstring description;      // adapter description
    bool connected = false;
    std::wstring standard;         // "Wi-Fi 6 (802.11ax)", ...
    std::wstring band;             // "2,4 GHz", "5 GHz", "6 GHz"
    unsigned long rx_mbps = 0;
    unsigned long tx_mbps = 0;
};

// Wireless interfaces via the Native Wifi API (no netsh text parsing: it is localized).
std::vector<WifiLink> read_wifi();

// "Wi-Fi 6 (802.11ax)" for DOT11_PHY_TYPE value; pure, for tests.
std::wstring wifi_standard_name(int phy_type);
// Band from a channel centre frequency in kHz.
std::wstring wifi_band_name(unsigned long center_khz);

} // namespace md
