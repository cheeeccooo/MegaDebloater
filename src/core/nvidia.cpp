#include "core/nvidia.h"

#include "platform/process.h"
#include "platform/strings.h"

#include <sstream>

namespace md {
namespace {

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

size_t indent_of(const std::string& line)
{
    size_t n = 0;
    while (n < line.size() && line[n] == ' ')
        ++n;
    return n;
}

int leading_int(const std::string& s)
{
    int v = 0;
    size_t i = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        v = v * 10 + (s[i++] - '0');
    return v;
}

} // namespace

std::vector<NvidiaGpu> parse_nvidia_smi(const std::string& output)
{
    std::vector<NvidiaGpu> gpus;
    std::istringstream in(output);
    std::string line;
    // Path of section titles by indentation, e.g. {"PCI", "GPU Link Info", "Link Width"}.
    std::vector<std::pair<size_t, std::string>> path;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (trim(line).empty())
            continue;
        const size_t ind = indent_of(line);
        if (ind == 0) {
            path.clear();
            if (line.rfind("GPU ", 0) == 0) {
                NvidiaGpu g;
                g.bus_id = to_wide(trim(line.substr(4)));
                gpus.push_back(std::move(g));
            }
            continue;
        }
        if (gpus.empty())
            continue;
        while (!path.empty() && path.back().first >= ind)
            path.pop_back();
        const size_t colon = line.find(" : ");
        if (colon == std::string::npos) {
            path.emplace_back(ind, trim(line));
            continue;
        }
        const std::string key = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 3));
        const std::string section = path.empty() ? std::string() : path.back().second;
        NvidiaGpu& g = gpus.back();
        if (key == "Product Name" && path.empty())
            g.name = to_wide(value);
        else if (section == "PCIe Generation" && key == "Max")
            g.max_gen = leading_int(value);
        else if (section == "PCIe Generation" && key == "Current")
            g.current_gen = leading_int(value);
        else if (section == "PCIe Generation" && key == "Device Max")
            g.device_max_gen = leading_int(value);
        else if (section == "PCIe Generation" && key == "Host Max")
            g.host_max_gen = leading_int(value);
        else if (section == "Link Width" && key == "Max")
            g.max_width = leading_int(value);
        else if (section == "Link Width" && key == "Current")
            g.current_width = leading_int(value);
        else if (section == "BAR1 Memory Usage" && key == "Total")
            g.bar1_total_mib = static_cast<unsigned long long>(leading_int(value));
        else if (section == "FB Memory Usage" && key == "Total")
            g.vram_total_mib = static_cast<unsigned long long>(leading_int(value));
    }
    return gpus;
}

std::vector<NvidiaGpu> read_nvidia_smi()
{
    const auto exe = find_program(L"nvidia-smi.exe");
    if (exe.empty())
        return {};
    const ProcessResult r = run_hidden(exe, L"-q", 15000);
    if (!r.started || r.timed_out || r.exit_code != 0)
        return {};
    return parse_nvidia_smi(r.output);
}

} // namespace md
