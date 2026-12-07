#pragma once

#include <string>
#include <vector>

namespace md {

struct NvidiaGpu {
    std::wstring name;
    std::wstring bus_id;      // "00000000:01:00.0"
    int max_gen = 0, current_gen = 0;
    int device_max_gen = 0, host_max_gen = 0;  // what the GPU and the slot support (newer drivers)
    int max_width = 0, current_width = 0;
    unsigned long long bar1_total_mib = 0;
    unsigned long long vram_total_mib = 0;
};

// Parses `nvidia-smi -q` (English output, one block per GPU). Pure, for tests.
std::vector<NvidiaGpu> parse_nvidia_smi(const std::string& output);

// Runs nvidia-smi -q if it exists (System32 or PATH). Empty if absent or failing.
std::vector<NvidiaGpu> read_nvidia_smi();

} // namespace md
