#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace md {

// PCI Express link of a device: generation (1 = 2.5 GT/s ... 5 = 32 GT/s, 6 = 64 GT/s) and lanes.
struct PcieLink {
    int current_gen = 0;
    int current_width = 0;
    int max_gen = 0;
    int max_width = 0;
    bool known() const { return current_gen > 0 && current_width > 0; }
};

// Reads DEVPKEY_PciDevice_{Current,Max}Link{Speed,Width} of a PnP device ("PCI\VEN_...").
std::optional<PcieLink> pcie_link(const std::wstring& instance_id);

// First ancestor (or the device itself) whose instance ID starts with "PCI\".
// For a disk ("SCSI\DISK&VEN_NVME...") this is its NVMe/AHCI controller.
std::wstring pci_ancestor(const std::wstring& instance_id);

// "PCIe 4.0" for generation 4.
std::wstring pcie_gen_name(int gen);

} // namespace md
