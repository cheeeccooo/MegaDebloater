#include "platform/devices.h"

#include <windows.h>
// initguid first: the DEVPKEY_PciDevice_* keys are defined (selectany) in this file.
#include <initguid.h>
#include <cfgmgr32.h>
#include <devpkey.h>
#include <pciprop.h>

#include <vector>

#pragma comment(lib, "cfgmgr32")

namespace md {
namespace {

std::optional<uint32_t> devnode_u32(DEVINST inst, const DEVPROPKEY& key)
{
    DEVPROPTYPE type = 0;
    uint32_t value = 0;
    ULONG size = sizeof(value);
    if (CM_Get_DevNode_PropertyW(inst, &key, &type, reinterpret_cast<PBYTE>(&value), &size, 0) != CR_SUCCESS)
        return std::nullopt;
    if (type != DEVPROP_TYPE_UINT32 && type != DEVPROP_TYPE_INT32)
        return std::nullopt;
    return value;
}

std::wstring instance_id_of(DEVINST inst)
{
    wchar_t id[MAX_DEVICE_ID_LEN] = {};
    if (CM_Get_Device_IDW(inst, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
        return {};
    return id;
}

bool starts_with_pci(const std::wstring& id)
{
    return id.size() > 4 && _wcsnicmp(id.c_str(), L"PCI\\", 4) == 0;
}

} // namespace

std::optional<PcieLink> pcie_link(const std::wstring& instance_id)
{
    DEVINST inst = 0;
    if (CM_Locate_DevNodeW(&inst, const_cast<wchar_t*>(instance_id.c_str()), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return std::nullopt;
    PcieLink link;
    link.current_gen = static_cast<int>(devnode_u32(inst, DEVPKEY_PciDevice_CurrentLinkSpeed).value_or(0));
    link.current_width = static_cast<int>(devnode_u32(inst, DEVPKEY_PciDevice_CurrentLinkWidth).value_or(0));
    link.max_gen = static_cast<int>(devnode_u32(inst, DEVPKEY_PciDevice_MaxLinkSpeed).value_or(0));
    link.max_width = static_cast<int>(devnode_u32(inst, DEVPKEY_PciDevice_MaxLinkWidth).value_or(0));
    if (!link.known())
        return std::nullopt;
    return link;
}

std::wstring pci_ancestor(const std::wstring& instance_id)
{
    DEVINST inst = 0;
    if (CM_Locate_DevNodeW(&inst, const_cast<wchar_t*>(instance_id.c_str()), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return {};
    for (int depth = 0; depth < 8; ++depth) {
        const std::wstring id = instance_id_of(inst);
        if (starts_with_pci(id))
            return id;
        DEVINST parent = 0;
        if (CM_Get_Parent(&parent, inst, 0) != CR_SUCCESS)
            break;
        inst = parent;
    }
    return {};
}

std::wstring pcie_gen_name(int gen)
{
    switch (gen) {
    case 1: return L"PCIe 1.0";
    case 2: return L"PCIe 2.0";
    case 3: return L"PCIe 3.0";
    case 4: return L"PCIe 4.0";
    case 5: return L"PCIe 5.0";
    case 6: return L"PCIe 6.0";
    default: return L"PCIe ?";
    }
}

} // namespace md
