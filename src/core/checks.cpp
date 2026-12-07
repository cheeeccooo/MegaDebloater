#include "core/checks.h"

#include "core/format.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <format>
#include <map>
#include <set>

namespace md {
namespace {

constexpr const wchar_t* kNeedsAdmin = L"non letto: serve amministratore";

std::wstring lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

CheckItem make(std::wstring id, std::wstring title, std::wstring current, std::wstring expected, Status status,
               std::wstring explanation, std::wstring action, std::wstring source, std::wstring reference)
{
    CheckItem c;
    c.id = std::move(id);
    c.title = std::move(title);
    c.current = std::move(current);
    c.expected = std::move(expected);
    c.status = status;
    c.explanation = std::move(explanation);
    c.action = std::move(action);
    c.source = std::move(source);
    c.reference = std::move(reference);
    return c;
}

CheckItem needs_admin(std::wstring id, std::wstring title, std::wstring source)
{
    return make(std::move(id), std::move(title), kNeedsAdmin, L"", Status::Unknown,
                L"Questo dato si legge solo con i diritti di amministratore. L'app aperta normalmente li ha; la modalità rapporto (--report) no.",
                L"", std::move(source), L"");
}

std::wstring yes_no(bool v, const wchar_t* yes = L"Attivo", const wchar_t* no = L"Spento")
{
    return v ? yes : no;
}

std::wstring link_text(int gen, int width)
{
    if (gen <= 0)
        return std::format(L"x{}", width);
    return std::format(L"{} x{}", pcie_gen_name(gen), width);
}

// ------------------------------------------------------------------ RAM
CheckGroup ram_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"ram", L"RAM", {} };
    const auto& mods = s.memory;
    if (mods.empty()) {
        g.items.push_back(make(L"ram.total", L"Memoria installata", fmt::bytes(s.ram_total), L"", Status::Info,
                               L"Windows non ha fornito il dettaglio dei moduli.", L"", L"Win32_ComputerSystem.TotalPhysicalMemory", L""));
        return g;
    }
    uint64_t total = 0;
    std::map<uint64_t, int> sizes;
    for (const auto& m : mods) {
        total += m.capacity;
        ++sizes[m.capacity];
    }
    std::wstring layout;
    for (const auto& [size, n] : sizes)
        layout += (layout.empty() ? L"" : L" + ") + std::format(L"{} × {}", n, fmt::bytes(size));
    g.items.push_back(make(L"ram.total", L"Memoria installata", std::format(L"{} ({})", fmt::bytes(total), layout), L"",
                           Status::Info, L"", L"", L"Win32_PhysicalMemory.Capacity",
                           std::format(L"{} ({})", fmt::bytes(total), layout)));

    for (const auto& m : mods) {
        std::wstring desc = m.manufacturer;
        if (!m.part_number.empty())
            desc += (desc.empty() ? L"" : L" ") + m.part_number;
        desc += std::format(L" · {}", fmt::bytes(m.capacity));
        if (m.configured_mts > 0)
            desc += std::format(L" · {} MT/s", m.configured_mts);
        if (m.voltage_mv > 0)
            desc += L" · " + fmt::decimal(m.voltage_mv / 1000.0, 2) + L" V";
        const std::wstring slot = SystemSnapshot::module_label(m);
        g.items.push_back(make(L"ram.module:" + slot, L"Modulo " + slot, desc, L"", Status::Info,
                               m.voltage_mv > 0 ? L"La tensione è quella che il BIOS dichiara a Windows: su molte schede resta quella standard anche con EXPO/XMP attivo." : L"",
                               L"",
                               L"Win32_PhysicalMemory (Manufacturer, PartNumber, DeviceLocator, BankLabel, ConfiguredVoltage)",
                               m.part_number + L" " + fmt::bytes(m.capacity)));
    }

    // Speed: the slowest module sets the pace; the nominal one comes from SMBIOS or from the part number.
    int configured = 0, nominal = 0;
    bool from_part = false;
    for (const auto& m : mods) {
        if (m.configured_mts > 0)
            configured = configured == 0 ? m.configured_mts : std::min(configured, m.configured_mts);
        const int n = m.nominal_mts();
        if (n > 0)
            nominal = nominal == 0 ? n : std::min(nominal, n);
        if (m.part_mts > m.rated_mts)
            from_part = true;
    }
    if (configured > 0) {
        const bool slow = nominal > 0 && configured + 50 < nominal;
        g.items.push_back(make(
            L"ram.speed", L"Velocità della RAM", std::format(L"{} MT/s", configured),
            nominal > 0 ? std::format(L"{} MT/s", nominal) : L"", slow ? Status::Attention : Status::Ok,
            slow ? L"La RAM va più piano della velocità per cui è venduta: il profilo EXPO (AMD) o XMP (Intel) è spento, di solito dopo un aggiornamento o un reset del BIOS."
                 : (from_part ? L"La velocità nominale è ricavata dal codice dei moduli: Windows riporta solo quella standard JEDEC."
                              : L"La RAM va alla velocità nominale."),
            slow ? L"Nel BIOS attiva il profilo di memoria: EXPO o XMP (spesso in «Tweaker», «AI Tweaker» o «OC» → «Extreme Memory Profile»), salva ed esci."
                 : L"",
            L"Win32_PhysicalMemory.ConfiguredClockSpeed e Speed; codice modello (PartNumber)",
            std::format(L"{} MT/s", configured)));
    }

    // Dual channel: modules spread over at least two channels.
    if (mods.size() >= 2) {
        std::set<wchar_t> channels;
        bool unknown = false;
        for (const auto& m : mods) {
            const wchar_t c = memory_channel(m.bank, m.slot);
            if (c == 0)
                unknown = true;
            else
                channels.insert(c);
        }
        if (unknown) {
            g.items.push_back(make(L"ram.channels", L"Dual channel", L"non verificabile", L"", Status::Info,
                                   L"Il BIOS non indica il canale di ogni slot.", L"Controlla sul manuale della scheda madre quali slot usare con due moduli (di solito A2 e B2).",
                                   L"Win32_PhysicalMemory.BankLabel e DeviceLocator", L""));
        } else {
            const bool dual = channels.size() >= 2;
            g.items.push_back(make(
                L"ram.channels", L"Dual channel", dual ? std::format(L"{} canali", channels.size()) : L"un solo canale",
                L"almeno 2 canali", dual ? Status::Ok : Status::Attention,
                dual ? L"I moduli sono distribuiti su più canali: la memoria lavora in parallelo."
                     : L"Tutti i moduli sono sullo stesso canale: la banda della memoria è dimezzata.",
                dual ? L"" : L"Sposta i moduli negli slot indicati dal manuale della scheda madre per due moduli (di solito A2 e B2).",
                L"Win32_PhysicalMemory.BankLabel e DeviceLocator", dual ? L"dual channel" : L"un canale"));
        }
        std::set<std::wstring> parts;
        for (const auto& m : mods)
            parts.insert(lower(m.part_number) + L"|" + std::to_wstring(m.capacity));
        if (parts.size() > 1)
            g.items.push_back(make(L"ram.mixed", L"Moduli diversi tra loro", L"sì", L"moduli uguali", Status::Info,
                                   L"Moduli di modello o capacità diversi possono costringere la RAM a una velocità più bassa o rendere instabile EXPO/XMP.",
                                   L"Se hai problemi di stabilità, usa un kit di moduli uguali.", L"Win32_PhysicalMemory.PartNumber", L""));
    }
    return g;
}

// ------------------------------------------------------------------ CPU
CheckGroup cpu_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"cpu", L"Processore", {} };
    const auto& c = s.cpu;
    g.items.push_back(make(L"cpu.model", L"Processore", short_cpu_name(c.name),
                           L"", Status::Info,
                           std::format(L"{} core, {} thread, frequenza base {} MHz.", c.cores, c.threads, c.base_mhz), L"",
                           L"Win32_Processor", short_cpu_name(c.name)));
    const auto& p = s.power;
    if (p.boost_ac) {
        const bool off = *p.boost_ac == 0 || (s.laptop && p.boost_dc && *p.boost_dc == 0);
        std::wstring cur = *p.boost_ac == 0 ? L"Spento" : L"Attivo";
        if (s.laptop && p.boost_dc)
            cur += *p.boost_dc == 0 ? L" (a batteria spento)" : L"";
        g.items.push_back(make(L"cpu.boost", L"Boost del processore", cur, L"Attivo", off ? Status::Attention : Status::Ok,
                               off ? L"Il piano energetico impedisce al processore di salire oltre la frequenza base: perdi molte prestazioni."
                                   : L"Il processore può salire oltre la frequenza base quando serve.",
                               off ? L"Torna al piano Bilanciato oppure, nelle impostazioni avanzate del piano, metti «Modalità boost prestazioni processore» su Attivata."
                                   : L"",
                               L"Piano energetico attivo: Modalità boost prestazioni processore (PERFBOOSTMODE)", cur));
    } else {
        g.items.push_back(make(L"cpu.boost", L"Boost del processore", L"non letto", L"Attivo", Status::Unknown,
                               L"Il piano energetico non ha fornito l'impostazione.", L"", L"Power API (PERFBOOSTMODE)", L""));
    }
    const bool hv = s.windows.hypervisor_present.value_or(false);
    const bool virt = hv || c.virtualization.value_or(false);
    g.items.push_back(make(L"cpu.virtualization", L"Virtualizzazione", virt ? (hv ? L"Attiva (in uso)" : L"Attiva") : L"Spenta",
                           L"", Status::Info,
                           L"Serve a Integrità della memoria, WSL, Windows Sandbox e alle macchine virtuali.",
                           virt ? L"" : L"Se ti serve, attivala nel BIOS: SVM Mode (AMD) o Intel Virtualization Technology (VT-x).",
                           L"Win32_ComputerSystem.HypervisorPresent, Win32_Processor.VirtualizationFirmwareEnabled",
                           virt ? L"attiva" : L"spenta"));
    return g;
}

// ------------------------------------------------------------------ GPU
CheckGroup gpu_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"gpu", L"Scheda video", {} };
    for (const auto& gpu : s.gpus) {
        const std::wstring key = L"gpu:" + gpu.pnp_id;
        std::wstring info = gpu.vram ? fmt::bytes(gpu.vram) + L" di memoria" : L"";
        g.items.push_back(make(key + L".model", gpu.name,
                               std::format(L"{}driver {} del {}", info.empty() ? L"" : info + L" · ", gpu.driver_version, fmt::date_ymd(gpu.driver_date)),
                               L"", Status::Info, L"", L"", L"Win32_VideoController, DXGI (memoria dedicata)", gpu.name));
        if (gpu.link && gpu.link->current_width > 0) {
            const PcieLink& l = *gpu.link;
            Status st = Status::Ok;
            std::wstring why, todo;
            std::wstring cur, ref;
            if (gpu.host_max_gen > 0) {
                // NVIDIA: best generation shared by GPU and slot; the current one drops at idle.
                cur = link_text(l.max_gen, l.current_width);
                ref = cur;
                if (l.current_gen > 0 && l.current_gen < l.max_gen)
                    why = std::format(L"Ora il collegamento è {}: a riposo la scheda lo rallenta per risparmiare energia e sotto carico torna a {}.",
                                      pcie_gen_name(l.current_gen), pcie_gen_name(l.max_gen));
            } else {
                cur = link_text(l.current_gen, l.current_width);
                ref = link_text(l.max_gen, l.current_width);
                if (l.current_gen < l.max_gen) {
                    st = Status::Info;
                    why = L"La generazione attuale è più bassa della massima: molte schede la abbassano a riposo per risparmiare energia. Controlla di nuovo con un gioco aperto.";
                }
            }
            const std::wstring expected = link_text(l.max_gen, l.max_width);
            if (l.max_width > 0 && l.current_width < l.max_width) {
                if (l.current_width >= 8) {
                    st = Status::Info;
                    why = std::format(L"La scheda usa {} linee su {}. Molte schede video di fascia media hanno solo 8 linee collegate anche se il chip ne dichiara 16: in quel caso x{} è il massimo. ",
                                      l.current_width, l.max_width, l.current_width) + why;
                    todo = L"Controlla sulla scheda tecnica della scheda video quante linee usa. Se sono di più, verifica che sia nello slot principale (il più vicino al processore) e senza riser.";
                } else {
                    st = Status::Attention;
                    why = std::format(L"La scheda usa solo {} linee su {}: perde prestazioni.", l.current_width, l.max_width);
                    todo = L"Mettila nello slot principale (il più vicino al processore), senza riser, e controlla nel BIOS la configurazione degli slot PCIe (Auto).";
                }
            }
            g.items.push_back(make(key + L".link", L"Collegamento PCIe", cur, expected, st, why, todo,
                                   gpu.nvidia ? L"SetupAPI DEVPKEY_PciDevice_CurrentLinkWidth/MaxLinkWidth, nvidia-smi -q (PCIe Generation: Device Max, Host Max)"
                                              : L"SetupAPI DEVPKEY_PciDevice_CurrentLinkSpeed/Width e MaxLinkSpeed/Width",
                                   ref));
        }
        if (gpu.rebar) {
            g.items.push_back(make(key + L".rebar", L"Resizable BAR", yes_no(*gpu.rebar), L"Attivo",
                                   *gpu.rebar ? Status::Ok : Status::Attention,
                                   *gpu.rebar ? L"Il processore può accedere a tutta la memoria della scheda video in un colpo solo."
                                              : L"Resizable BAR è spento: in molti giochi perdi qualche punto percentuale di prestazioni.",
                                   *gpu.rebar ? L"" : L"Nel BIOS attiva «Above 4G Decoding» e «Re-Size BAR Support» (serve l'avvio UEFI e, di solito, CSM spento).",
                                   gpu.rebar_source, yes_no(*gpu.rebar)));
        } else {
            g.items.push_back(make(key + L".rebar", L"Resizable BAR", L"non verificabile", L"", Status::Info,
                                   L"Per questa scheda video Windows non espone lo stato di Resizable BAR. Lo mostra il pannello del produttore (AMD Software, Intel Arc Control).",
                                   L"", L"nvidia-smi (solo NVIDIA)", L""));
        }
    }
    if (!s.gpus.empty()) {
        std::wstring cur = !s.hags_mode ? L"Predefinita del driver" : (*s.hags_mode == 2 ? L"Attiva" : L"Spenta");
        g.items.push_back(make(L"gpu.hags", L"Pianificazione GPU con accelerazione hardware", cur, L"", Status::Info,
                               L"Fa gestire la memoria video alla scheda invece che al processore. Serve a DLSS Frame Generation; altrimenti la differenza è piccola.",
                               L"Impostazioni → Sistema → Schermo → Grafica → Modifica impostazioni grafiche predefinite.",
                               L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers, HwSchMode", cur));
    }
    return g;
}

// ------------------------------------------------------------------ disks
CheckItem disk_health_item(const SystemSnapshot& s, const DiskInfo& d)
{
    const std::wstring key = L"disk:" + d.model;
    std::wstring cur = d.health;
    Status st = d.health == L"Buona" ? Status::Ok : (d.health == L"Sconosciuta" ? Status::Info : Status::Attention);
    std::wstring why = st == Status::Attention ? L"Windows segnala un problema di salute del disco." : L"";
    if (d.reliability == ReadState::Ok) {
        if (d.wear)
            cur += std::format(L" · usura {}%", *d.wear);
        if (d.power_on_hours)
            cur += L" · " + fmt::number(*d.power_on_hours) + L" ore accese";
        const uint64_t errors = d.read_errors.value_or(0) + d.write_errors.value_or(0);
        cur += errors ? L" · " + fmt::number(errors) + L" errori" : L" · nessun errore";
        if (d.wear && *d.wear >= 80) {
            st = Status::Attention;
            why += L" Il disco ha consumato gran parte delle scritture garantite.";
        }
        if (errors) {
            st = Status::Attention;
            why += L" Il disco ha registrato errori di lettura o scrittura.";
        }
    } else if (d.reliability == ReadState::NeedsAdmin || !s.elevated) {
        cur += L" · usura ed errori: " + std::wstring(kNeedsAdmin);
    }
    return make(key + L".health", L"Salute di " + d.model, cur, L"Buona, usura sotto l'80%, nessun errore", st,
                why.empty() ? L"" : why,
                st == Status::Attention ? L"Fai subito un backup dei file importanti e valuta la sostituzione del disco." : L"",
                L"MSFT_PhysicalDisk.HealthStatus, MSFT_StorageReliabilityCounter (Wear, PowerOnHours, ReadErrorsTotal, WriteErrorsTotal)",
                L"");
}

CheckGroup disks_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"disks", L"Dischi", {} };
    for (const auto& d : s.disks) {
        const std::wstring key = L"disk:" + d.model;
        std::wstring letters;
        for (const auto& l : d.letters)
            letters += (letters.empty() ? L"" : L", ") + l;
        std::wstring cur = std::format(L"{}{} · {} · {}", d.bus, d.media.empty() ? L"" : L" " + d.media, fmt::bytes(d.size), d.partition_style);
        if (!letters.empty())
            cur += L" · " + letters;
        g.items.push_back(make(key + L".model", d.model, cur, L"",
                               d.system && d.partition_style == L"MBR" ? Status::Info : Status::Info,
                               (d.firmware.empty() ? L"" : L"Firmware " + d.firmware + L". ") +
                                   (d.system && d.partition_style == L"MBR" ? L"Il disco di Windows è MBR: Windows 11 richiede l'avvio UEFI con disco GPT." : L""),
                               L"", L"MSFT_PhysicalDisk, MSFT_Disk.PartitionStyle", d.model + L" " + d.bus));
        if (d.link && d.link->known()) {
            const PcieLink& l = *d.link;
            const bool slow = (l.max_gen > 0 && l.current_gen < l.max_gen) || (l.max_width > 0 && l.current_width < l.max_width);
            g.items.push_back(make(key + L".link", L"Collegamento PCIe di " + d.model, link_text(l.current_gen, l.current_width),
                                   link_text(l.max_gen, l.max_width), slow ? Status::Attention : Status::Ok,
                                   slow ? L"Il disco è collegato più lentamente di quanto può: lo slot M.2 è più vecchio, condivide le linee con altro o è impostato così nel BIOS."
                                        : L"Il disco usa tutto il collegamento che supporta.",
                                   slow ? L"Controlla sul manuale della scheda madre quale slot M.2 è collegato al processore e a che generazione; nel BIOS lascia gli slot su Auto." : L"",
                                   L"SetupAPI DEVPKEY_PciDevice_CurrentLinkSpeed/Width e MaxLinkSpeed/Width del controller NVMe",
                                   link_text(l.current_gen, l.current_width)));
        }
        g.items.push_back(disk_health_item(s, d));
    }
    if (s.trim_enabled) {
        const bool on = *s.trim_enabled;
        g.items.push_back(make(L"disk.trim", L"TRIM", yes_no(on), L"Attivo", on ? Status::Ok : Status::Attention,
                               on ? L"Windows dice agli SSD quali blocchi sono liberi: restano veloci nel tempo."
                                  : L"Senza TRIM gli SSD rallentano e si consumano prima.",
                               on ? L"" : L"Da terminale amministratore: fsutil behavior set DisableDeleteNotify 0",
                               L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem, DisableDeleteNotification (come fsutil behavior query DisableDeleteNotify)",
                               yes_no(on)));
    }
    return g;
}

// ------------------------------------------------------------------ monitors
CheckGroup displays_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"displays", L"Monitor", {} };
    for (const auto& d : s.displays) {
        const std::wstring key = L"display:" + d.device_path;
        const std::wstring name = d.name.empty() ? d.gdi_name : d.name;
        const bool native = d.native_width == 0 || (d.width == d.native_width && d.height == d.native_height);
        g.items.push_back(make(key + L".mode", name, std::format(L"{} × {} · {}", d.width, d.height, d.connection),
                               d.native_width ? std::format(L"nativa {} × {}", d.native_width, d.native_height) : L"",
                               Status::Info,
                               native ? L"Risoluzione nativa del monitor." : L"La risoluzione non è quella nativa: le immagini sono meno nitide.",
                               native ? L"" : L"Impostazioni → Sistema → Schermo → Risoluzione dello schermo: scegli quella «(consigliata)».",
                               L"QueryDisplayConfig, EnumDisplaySettingsEx", std::format(L"{} × {}", d.width, d.height)));

        const int hz = static_cast<int>(std::lround(d.refresh_hz));
        const bool low = d.max_refresh_hz > 0 && hz + 1 < d.max_refresh_hz;
        std::wstring why = low ? L"Il monitor è impostato su una frequenza più bassa del massimo disponibile: movimento meno fluido."
                               : L"Il monitor va alla frequenza massima disponibile.";
        std::wstring todo = low ? L"Impostazioni → Sistema → Schermo → Schermo avanzato → Scegli una frequenza di aggiornamento." : L"";
        if (d.is_hdmi) {
            why += L" È collegato in HDMI: molti monitor in HDMI hanno una frequenza massima più bassa che in DisplayPort.";
            if (d.edid_max_hz > d.max_refresh_hz + 1)
                why += std::format(L" Il monitor dichiara fino a {} Hz.", d.edid_max_hz);
            todo += (todo.empty() ? L"" : L" ") + std::wstring(L"Se scheda video e monitor hanno DisplayPort, prova con quel cavo.");
        }
        g.items.push_back(make(key + L".refresh", L"Frequenza di " + name, std::format(L"{} Hz", hz),
                               d.max_refresh_hz ? std::format(L"{} Hz", d.max_refresh_hz) : L"",
                               low ? Status::Attention : (d.is_hdmi ? Status::Info : Status::Ok), why, todo,
                               L"EnumDisplaySettingsEx (modi disponibili alla risoluzione attuale), EDID (limiti di frequenza)",
                               std::format(L"{} Hz", hz)));
        const std::wstring hdr = !d.hdr_supported ? L"Non supportato" : (d.hdr_enabled ? L"Attivo" : L"Supportato, spento");
        g.items.push_back(make(key + L".hdr", L"HDR di " + name, hdr, L"", Status::Info,
                               d.hdr_supported ? L"Con contenuti HDR i colori e la luminosità sono più ampi; sul desktop molti preferiscono tenerlo spento."
                                               : L"",
                               d.hdr_supported ? L"Impostazioni → Sistema → Schermo → Usa HDR." : L"",
                               L"QueryDisplayConfig (DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO)", hdr));
    }
    return g;
}

// ------------------------------------------------------------------ network
CheckGroup network_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"network", L"Rete", {} };
    for (const auto& n : s.nets) {
        const std::wstring key = L"net:" + n.guid;
        if (n.wifi) {
            std::wstring cur = L"non collegato";
            if (n.connected) {
                cur = n.wifi_standard.empty() ? L"collegato" : n.wifi_standard;
                if (!n.wifi_band.empty())
                    cur += L" · " + n.wifi_band;
                if (n.link_bps)
                    cur += L" · " + fmt::bits_per_second(n.link_bps);
            }
            g.items.push_back(make(key + L".link", n.description, cur, L"", Status::Info,
                                   L"La velocità del Wi-Fi cambia con la distanza e i muri: è solo informativa.", L"",
                                   L"MSFT_NetAdapter.Speed, Native Wifi API (WlanQueryInterface)", L""));
            continue;
        }
        if (!n.connected) {
            g.items.push_back(make(key + L".link", n.description, L"cavo non collegato",
                                   n.max_bps ? fmt::bits_per_second(n.max_bps) : L"", Status::Info,
                                   L"La scheda di rete non ha un cavo collegato (o l'altro capo è spento).", L"",
                                   L"MSFT_NetAdapter (MediaConnectState, Speed), *SpeedDuplex", L""));
            continue;
        }
        const bool slow = n.max_bps > 0 && n.link_bps + 1'000'000 < n.max_bps;
        g.items.push_back(make(key + L".link", n.description, fmt::bits_per_second(n.link_bps),
                               n.max_bps ? fmt::bits_per_second(n.max_bps) : L"", slow ? Status::Attention : Status::Ok,
                               slow ? L"La scheda si è collegata più piano del suo massimo: di solito un cavo vecchio o rovinato (servono cavi Cat 5e o migliori) o una porta del router più lenta."
                                    : L"La scheda è collegata alla sua velocità massima.",
                               slow ? L"Prova un altro cavo e un'altra porta del router o dello switch. Se anche il router è più lento, è normale." : L"",
                               L"MSFT_NetAdapter.Speed, MSFT_NetAdapterAdvancedPropertySettingData (*SpeedDuplex)",
                               fmt::bits_per_second(n.link_bps)));
    }
    return g;
}

// ------------------------------------------------------------------ firmware and security
CheckItem secure_boot_item(const SystemSnapshot& s)
{
    const auto& f = s.firmware;
    if (!f.secure_boot)
        return make(L"fw.secureboot", L"Secure Boot", L"non letto", L"Attivo", Status::Unknown, L"", L"",
                    L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State, UEFISecureBootEnabled", L"");
    const bool on = *f.secure_boot;
    return make(L"fw.secureboot", L"Secure Boot", yes_no(on), L"Attivo", on ? Status::Ok : Status::Attention,
                on ? L"All'accensione partono solo programmi di avvio firmati: protegge dai virus che si nascondono prima di Windows."
                   : L"Secure Boot è spento: alcuni giochi con anti-cheat e Windows 11 stesso lo richiedono.",
                on ? L"" : L"Nel BIOS: Boot → Secure Boot → Enabled (con CSM spento). Se chiede le chiavi, scegli «Install default keys».",
                L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State, UEFISecureBootEnabled", yes_no(on));
}

CheckItem tpm_item(const SystemSnapshot& s)
{
    const auto& f = s.firmware;
    if (!f.tpm_present)
        return make(L"fw.tpm", L"TPM", L"non trovato", L"2.0 attivo", Status::Attention,
                    L"Il TPM custodisce le chiavi di BitLocker e di Windows Hello ed è richiesto da Windows 11.",
                    L"Nel BIOS attiva il TPM del processore: AMD fTPM (o «Firmware TPM») oppure Intel PTT.",
                    L"Tbsi_GetDeviceInfo, Win32_Tpm", L"assente");
    std::wstring cur = L"Versione " + f.tpm_version;
    Status st = f.tpm_version == L"2.0" ? Status::Ok : Status::Attention;
    if (f.tpm_details == ReadState::Ok && f.tpm_enabled && f.tpm_activated) {
        const bool ready = *f.tpm_enabled && *f.tpm_activated;
        cur += ready ? L", attivo" : L", non attivo";
        if (!ready)
            st = Status::Attention;
    } else if (f.tpm_details == ReadState::NeedsAdmin) {
        cur += L" (stato: " + std::wstring(kNeedsAdmin) + L")";
    }
    return make(L"fw.tpm", L"TPM", cur, L"2.0 attivo", st,
                L"Il TPM custodisce le chiavi di BitLocker e di Windows Hello ed è richiesto da Windows 11.",
                st == Status::Ok ? L"" : L"Nel BIOS attiva il TPM del processore: AMD fTPM oppure Intel PTT.",
                L"Tbsi_GetDeviceInfo (versione), Win32_Tpm (stato, serve amministratore)", L"TPM " + f.tpm_version);
}

CheckGroup firmware_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"firmware", L"Firmware e sicurezza", {} };
    const auto& f = s.firmware;
    std::wstring bios = f.bios_vendor + L" " + f.bios_version;
    if (!f.bios_date.empty())
        bios += L" del " + fmt::date_ymd(f.bios_date);
    std::wstring board = s.board_manufacturer + L" " + s.board_model;
    g.items.push_back(make(L"fw.bios", L"BIOS", bios, L"", Status::Info,
                           L"Scheda madre: " + board + L". Gli aggiornamenti del BIOS riportano spesso le impostazioni ai valori di fabbrica (EXPO/XMP, Resizable BAR, TPM, Secure Boot): dopo un aggiornamento usa «Confronta col riferimento».",
                           L"Gli aggiornamenti si scaricano dalla pagina di supporto del produttore della scheda madre.",
                           L"Win32_BIOS (SMBIOSBIOSVersion, ReleaseDate), Win32_BaseBoard", f.bios_version));
    g.items.push_back(make(L"fw.uefi", L"Modalità di avvio", f.uefi ? L"UEFI" : L"Legacy (BIOS)", L"UEFI",
                           f.uefi ? Status::Ok : Status::Attention,
                           f.uefi ? L"Avvio moderno, necessario per Secure Boot e Resizable BAR."
                                  : L"Windows si avvia in modalità legacy: niente Secure Boot né Resizable BAR.",
                           f.uefi ? L"" : L"Serve convertire il disco in GPT (mbr2gpt) e poi spegnere CSM nel BIOS: fallo con calma e con un backup.",
                           L"GetFirmwareType", f.uefi ? L"UEFI" : L"Legacy"));
    g.items.push_back(secure_boot_item(s));
    g.items.push_back(tpm_item(s));
    if (f.vbs_status) {
        const std::wstring vbs = *f.vbs_status == 2 ? L"Attiva" : (*f.vbs_status == 1 ? L"Configurata, non in esecuzione" : L"Spenta");
        const std::wstring hvci = f.hvci_running.value_or(false) ? L"attiva" : L"spenta";
        g.items.push_back(make(L"fw.vbs", L"Sicurezza basata sulla virtualizzazione", vbs + L" · Integrità della memoria " + hvci,
                               L"", Status::Info,
                               L"Isola parti di Windows in una macchina virtuale protetta. Integrità della memoria blocca i driver non sicuri; costa poche prestazioni nei giochi.",
                               L"Sicurezza di Windows → Sicurezza dispositivi → Isolamento core.",
                               L"Win32_DeviceGuard (VirtualizationBasedSecurityStatus, SecurityServicesRunning)",
                               vbs + L" / " + hvci));
    }
    return g;
}

// ------------------------------------------------------------------ devices and drivers
CheckGroup devices_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"devices", L"Dispositivi", {} };
    if (s.problem_devices.empty()) {
        g.items.push_back(make(L"devices.ok", L"Dispositivi", L"tutti funzionanti", L"", Status::Ok,
                               L"Gestione dispositivi non segnala problemi.", L"", L"Win32_PnPEntity (ConfigManagerErrorCode)", L""));
        return g;
    }
    for (const auto& d : s.problem_devices) {
        const bool disabled = d.error_code == 22;
        // No driver installed: often an optional component (e.g. a Bluetooth audio function) while the
        // rest of the hardware works. A device that fails is more serious.
        const bool no_driver = d.error_code == 28;
        const Status st = disabled ? Status::Info : (no_driver ? Status::Warning : Status::Attention);
        std::wstring why = device_error_text(d.error_code);
        if (no_driver)
            why += L" Spesso è una funzione opzionale di un dispositivo che per il resto funziona (per esempio l'audio Bluetooth LE di una scheda Wi-Fi): se non ti serve, puoi ignorarla o disattivarla.";
        g.items.push_back(make(L"device:" + d.pnp_id, d.name, std::format(L"codice {}", d.error_code), L"funzionante", st, why,
                               disabled ? L"Se l'hai disattivato tu, va bene così."
                               : no_driver ? L"Se ti serve, installa il driver più recente del produttore (della scheda madre o del dispositivo). Se non ti serve, in Gestione dispositivi fai tasto destro → Disattiva dispositivo: diventa informativo."
                                           : L"Apri Gestione dispositivi (tasto destro su Start), fai doppio clic sul dispositivo e guarda lo stato. Di solito si risolve installando il driver del produttore.",
                               L"Win32_PnPEntity.ConfigManagerErrorCode, " + d.pnp_id, L""));
    }
    return g;
}

CheckGroup drivers_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"drivers", L"Driver", {} };
    for (const auto& d : s.drivers) {
        const bool old = d.age_days > 365;
        g.items.push_back(make(L"driver:" + d.category + L":" + d.device, d.category + L" · " + d.device,
                               std::format(L"{} del {}", d.version, fmt::date_ymd(d.date)), L"", Status::Info,
                               (old ? L"Più vecchio di un anno. " : L"") + std::wstring(L"Produttore: ") + d.provider +
                                   (d.provider.ends_with(L".") ? L"" : L"."),
                               old ? L"Controlla se c'è una versione nuova sulla pagina di supporto del produttore (della scheda madre per chipset, rete, audio e Bluetooth)." : L"",
                               L"Win32_PnPSignedDriver (DriverVersion, DriverDate, DriverProviderName)", d.version));
    }
    return g;
}

// ------------------------------------------------------------------ power
CheckGroup power_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"power", L"Energia", {} };
    const auto& p = s.power;
    const bool balanced = p.scheme_kind == L"balanced";
    g.items.push_back(make(L"power.scheme", L"Piano energetico", p.scheme_name.empty() ? L"non letto" : p.scheme_name, L"Bilanciato",
                           balanced ? Status::Ok : (p.scheme_kind == L"custom" ? Status::Info : Status::Attention),
                           balanced ? L"Il piano Bilanciato lascia salire il processore al massimo quando serve e lo fa riposare quando non serve."
                                    : L"Con i processori recenti «Prestazioni elevate» o «Prestazioni ottimali» non danno più velocità, ma tengono il processore sempre sveglio: più consumo e calore. Su alcuni processori AMD con due gruppi di core (X3D) servono al Bilanciato per scegliere i core giusti.",
                           balanced ? L"" : L"Pannello di controllo → Opzioni risparmio energia → Bilanciato.",
                           L"PowerGetActiveScheme", p.scheme_kind));
    auto both = [&](const std::optional<unsigned>& ac, const std::optional<unsigned>& dc) {
        std::wstring v = ac ? fmt::duration_seconds(*ac) : L"non letto";
        if (s.laptop && dc)
            v += L" · a batteria " + fmt::duration_seconds(*dc);
        return v;
    };
    const std::wstring sleep = both(p.sleep_ac_s, p.sleep_dc_s);
    g.items.push_back(make(L"power.sleep", L"Sospensione dopo", sleep, L"", Status::Info,
                           L"Valore attuale di Windows: scegli tu quello che preferisci.",
                           L"Impostazioni → Sistema → Alimentazione → Schermo, sospensione e ibernazione.", L"Power API (STANDBYIDLE)", sleep));
    const std::wstring screen = both(p.display_ac_s, p.display_dc_s);
    g.items.push_back(make(L"power.display", L"Spegnimento dello schermo dopo", screen, L"", Status::Info,
                           L"Valore attuale di Windows: scegli tu quello che preferisci.",
                           L"Impostazioni → Sistema → Alimentazione → Schermo, sospensione e ibernazione.", L"Power API (VIDEOIDLE)", screen));
    const std::wstring hib = !p.hibernate_supported ? L"Non disponibile" : yes_no(p.hibernate_enabled, L"Attiva", L"Spenta");
    g.items.push_back(make(L"power.hibernate", L"Ibernazione", hib, L"", Status::Info,
                           L"Salva il lavoro sul disco e spegne il PC. Il file hiberfil.sys occupa spazio pari a una parte della RAM.",
                           L"", L"GetPwrCapabilities, hiberfil.sys", hib));
    if (p.fast_startup) {
        const bool on = *p.fast_startup && p.hibernate_enabled;
        g.items.push_back(make(L"power.faststartup", L"Avvio rapido", yes_no(on), L"", Status::Info,
                               L"Allo spegnimento Windows salva il kernel su disco per ripartire prima. Con alcuni driver o con il dual boot può dare problemi; il riavvio non lo usa.",
                               L"Pannello di controllo → Opzioni risparmio energia → Specifica comportamento pulsanti di alimentazione.",
                               L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power, HiberbootEnabled", yes_no(on)));
    }
    if (p.has_battery)
        g.items.push_back(make(L"power.battery", L"Batteria",
                               std::format(L"{}%{}", p.battery_percent, p.on_ac ? L" · collegato alla corrente" : L" · a batteria"), L"",
                               Status::Info, L"", L"", L"GetSystemPowerStatus", L""));
    return g;
}

// ------------------------------------------------------------------ Windows
CheckItem activation_item(const SystemSnapshot& s)
{
    const auto& w = s.windows;
    if (w.activation_state != ReadState::Ok)
        return make(L"win.activation", L"Attivazione di Windows", L"non letto", L"Attivato", Status::Unknown, L"", L"",
                    L"SoftwareLicensingProduct", L"");
    static const wchar_t* names[] = { L"Non attivato", L"Attivato", L"Periodo di prova", L"Periodo di tolleranza",
                                      L"Non originale", L"Notifiche: non attivato", L"Periodo di tolleranza esteso" };
    const int st = w.license_status;
    const std::wstring state = st >= 0 && st <= 6 ? names[st] : L"Sconosciuto";
    std::wstring cur = state;
    if (!w.license_channel.empty())
        cur += L" (" + w.license_channel + L")";
    const bool ok = st == 1;
    std::wstring why = ok ? L"Windows è attivato." : L"Windows non è attivato: alcune personalizzazioni sono bloccate e compare la scritta in basso a destra.";
    if (!ok && w.license_reason)
        why += L" " + activation_error_text(w.license_reason);
    return make(L"win.activation", L"Attivazione di Windows", cur, L"Attivato", ok ? Status::Ok : Status::Attention, why,
                ok ? L"" : L"Impostazioni → Sistema → Attivazione: «Risoluzione dei problemi». Con licenza OEM nel BIOS, accedi con l'account Microsoft collegato alla licenza o inserisci la chiave.",
                L"SoftwareLicensingProduct (LicenseStatus, LicenseStatusReason, ProductKeyChannel)", state);
}

CheckItem bitlocker_item(const SystemSnapshot& s)
{
    const auto& w = s.windows;
    if (w.bitlocker_state == ReadState::NeedsAdmin)
        return needs_admin(L"win.bitlocker", L"BitLocker e crittografia", L"Win32_EncryptableVolume");
    if (w.bitlocker_state != ReadState::Ok)
        return make(L"win.bitlocker", L"BitLocker e crittografia", L"non letto", L"", Status::Unknown, L"", L"",
                    L"Win32_EncryptableVolume", L"");
    std::wstring cur, ref;
    bool waiting = false;
    for (const auto& v : w.bitlocker) {
        std::wstring st;
        if (v.conversion == 0)
            st = L"non cifrato";
        else if (v.conversion == 1 && v.protection == 1)
            st = L"cifrato";
        else if (v.conversion == 1 && v.protection == 0) {
            st = L"cifrato, protezione sospesa o in attesa di attivazione";
            waiting = true;
        } else if (v.conversion == 2)
            st = L"cifratura in corso";
        else if (v.conversion == 3)
            st = L"decifratura in corso";
        else
            st = L"in pausa";
        cur += (cur.empty() ? L"" : L" · ") + v.letter + L" " + st;
    }
    if (cur.empty())
        cur = L"nessun volume";
    ref = cur;
    return make(L"win.bitlocker", L"BitLocker e crittografia", cur, L"", waiting ? Status::Warning : Status::Info,
                waiting ? L"Un volume è cifrato ma la chiave è in chiaro sul disco («in attesa di attivazione»): succede con la crittografia automatica del dispositivo. Per ora non protegge niente, ma alla prima occasione Windows può attivarla e chiedere la chiave di ripristino."
                        : L"BitLocker cifra il disco: se il PC viene rubato i file non si leggono. Tieni da parte la chiave di ripristino.",
                waiting ? L"Decidi: o la attivi salvando la chiave di ripristino, o la spegni (Impostazioni → Privacy e sicurezza → Crittografia del dispositivo)." : L"",
                L"Win32_EncryptableVolume (ProtectionStatus, ConversionStatus)", ref);
}

CheckItem update_item(const SystemSnapshot& s)
{
    const auto& w = s.windows;
    if (w.last_update_date.empty())
        return make(L"win.update", L"Windows Update", L"nessun aggiornamento nella cronologia", L"", Status::Info, L"", L"",
                    L"Windows Update Agent (IUpdateSearcher::QueryHistory)", L"");
    const int days = [&] {
        SYSTEMTIME st{};
        st.wYear = static_cast<WORD>(std::stoi(w.last_update_date.substr(0, 4)));
        st.wMonth = static_cast<WORD>(std::stoi(w.last_update_date.substr(5, 2)));
        st.wDay = static_cast<WORD>(std::stoi(w.last_update_date.substr(8, 2)));
        FILETIME f{};
        SystemTimeToFileTime(&st, &f);
        const int64_t t = (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
        return static_cast<int>((fmt::now_utc_ticks() - t) / (10'000'000LL * 86400));
    }();
    const bool old = days > 60;
    return make(L"win.update", L"Ultimo aggiornamento installato", fmt::date_ymd(w.last_update_date),
                L"", old ? Status::Warning : Status::Info,
                w.last_update_title + (old ? L" Sono passati più di due mesi: controlla che Windows Update funzioni." : L""),
                old ? L"Impostazioni → Windows Update → Verifica disponibilità aggiornamenti." : L"",
                L"Windows Update Agent (IUpdateSearcher::QueryHistory)", L"");
}

CheckItem reboot_item(const SystemSnapshot& s)
{
    const bool p = s.windows.pending_reboot;
    return make(L"win.reboot", L"Riavvio in sospeso", p ? L"sì" : L"no", L"", p ? Status::Info : Status::Ok,
                p ? L"Un aggiornamento aspetta un riavvio per finire l'installazione." : L"",
                p ? L"Riavvia quando ti è comodo." : L"",
                L"HKLM\\...\\Component Based Servicing\\RebootPending, WindowsUpdate\\Auto Update\\RebootRequired", L"");
}

CheckItem restore_item(const SystemSnapshot& s)
{
    const auto& w = s.windows;
    if (!w.system_protection)
        return needs_admin(L"win.restore", L"Protezione sistema", L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SPP\\Clients");
    const bool on = *w.system_protection;
    std::wstring cur = yes_no(on, L"Attiva", L"Spenta");
    if (w.restore_state == ReadState::Ok)
        cur += w.restore_points == 1 ? L" · 1 punto di ripristino" : std::format(L" · {} punti di ripristino", w.restore_points);
    else if (w.restore_state == ReadState::NeedsAdmin)
        cur += L" · punti di ripristino: " + std::wstring(kNeedsAdmin);
    return make(L"win.restore", L"Protezione sistema", cur, L"Attiva", on ? Status::Ok : Status::Attention,
                on ? L"Windows può creare punti di ripristino: l'app ne crea uno prima di ogni gruppo di modifiche al sistema."
                   : L"Senza Protezione sistema non si possono creare punti di ripristino: è la rete di sicurezza prima delle modifiche al sistema.",
                on ? L"" : L"Cerca «Crea un punto di ripristino» → seleziona il disco di Windows → Configura → Attiva protezione sistema (5-10% di spazio basta).",
                L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SPP\\Clients, root\\default:SystemRestore",
                yes_no(on, L"Attiva", L"Spenta"));
}

CheckGroup windows_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"windows", L"Windows", {} };
    const auto& w = s.windows;
    const bool w11 = w.version.is_windows11();
    g.items.push_back(make(L"win.version", L"Edizione e versione", w.version.to_string(), L"", w11 ? Status::Info : Status::Attention,
                           w11 ? L"" : L"MegaDebloater è pensata solo per Windows 11.", L"",
                           L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion (EditionID, DisplayVersion, CurrentBuildNumber, UBR)",
                           w.version.edition + L" " + w.version.display_version + L" " + std::to_wstring(w.version.build)));
    g.items.push_back(activation_item(s));
    g.items.push_back(bitlocker_item(s));
    g.items.push_back(restore_item(s));
    std::wstring pf = w.pagefile_automatic ? L"Gestito da Windows" : L"Impostato a mano";
    for (const auto& f : w.pagefiles)
        pf += L" · " + f;
    g.items.push_back(make(L"win.pagefile", L"File di paging", pf, L"", Status::Info,
                           L"Il file di paging aiuta quando la RAM finisce. Gestito da Windows è la scelta giusta quasi sempre.",
                           L"", L"Win32_ComputerSystem.AutomaticManagedPagefile, Win32_PageFileUsage",
                           w.pagefile_automatic ? L"automatico" : L"manuale"));
    g.items.push_back(update_item(s));
    g.items.push_back(reboot_item(s));
    return g;
}

CheckGroup gaming_group(const SystemSnapshot& s)
{
    CheckGroup g{ L"gaming", L"Gioco", {} };
    const bool on = s.game_mode.value_or(true);
    g.items.push_back(make(L"game.mode", L"Modalità gioco", yes_no(on, L"Attiva", L"Spenta"), L"Attiva", on ? Status::Ok : Status::Attention,
                           on ? L"Mentre giochi Windows rimanda aggiornamenti e notifiche e dà la precedenza al gioco."
                              : L"Senza modalità gioco Windows può avviare aggiornamenti e attività di sfondo mentre giochi.",
                           on ? L"" : L"Impostazioni → Giochi → Modalità gioco → Attiva.",
                           L"HKCU\\Software\\Microsoft\\GameBar, AutoGameModeEnabled (assente = attiva)", yes_no(on, L"Attiva", L"Spenta")));
    return g;
}

// ------------------------------------------------------------------ security (Salute)
CheckItem antivirus_item(const SystemSnapshot& s)
{
    const auto& sec = s.security;
    for (const auto& a : sec.antivirus) {
        if (a.enabled && lower(a.name).find(L"defender") == std::wstring::npos)
            return make(L"sec.antivirus", L"Antivirus", a.name + (a.up_to_date ? L" · aggiornato" : L" · da aggiornare"), L"attivo e aggiornato",
                        a.up_to_date ? Status::Ok : Status::Attention, L"Un antivirus di terze parti protegge il PC al posto di Microsoft Defender.",
                        a.up_to_date ? L"" : L"Apri l'antivirus e aggiorna le definizioni.", L"root\\SecurityCenter2: AntiVirusProduct", L"");
    }
    if (sec.defender_state == ReadState::Ok) {
        const bool rt = sec.defender_realtime.value_or(false);
        std::wstring cur = rt ? L"Microsoft Defender · protezione in tempo reale attiva" : L"Microsoft Defender · protezione in tempo reale spenta";
        if (!sec.defender_signatures.empty())
            cur += L" · definizioni del " + fmt::date_ymd(sec.defender_signatures);
        return make(L"sec.antivirus", L"Antivirus", cur, L"attivo", rt ? Status::Ok : Status::Attention,
                    rt ? L"Microsoft Defender controlla i file mentre li apri." : L"Nessun antivirus controlla i file in tempo reale.",
                    rt ? L"" : L"Sicurezza di Windows → Protezione da virus e minacce → Gestisci impostazioni → Protezione in tempo reale.",
                    L"root\\Microsoft\\Windows\\Defender: MSFT_MpComputerStatus", L"");
    }
    for (const auto& a : sec.antivirus)
        if (a.enabled)
            return make(L"sec.antivirus", L"Antivirus", a.name, L"attivo", Status::Ok, L"", L"", L"root\\SecurityCenter2: AntiVirusProduct", L"");
    return make(L"sec.antivirus", L"Antivirus", L"non letto", L"attivo", Status::Unknown, L"", L"",
                L"MSFT_MpComputerStatus, root\\SecurityCenter2", L"");
}

CheckItem firewall_item(const SystemSnapshot& s)
{
    const auto& sec = s.security;
    std::wstring off;
    auto check = [&](const std::optional<bool>& v, const wchar_t* name) {
        if (v && !*v)
            off += (off.empty() ? L"" : L", ") + std::wstring(name);
    };
    check(sec.firewall_domain, L"dominio");
    check(sec.firewall_private, L"privata");
    check(sec.firewall_public, L"pubblica");
    if (!sec.firewall_domain && !sec.firewall_private && !sec.firewall_public)
        return make(L"sec.firewall", L"Firewall", L"non letto", L"Attivo", Status::Unknown, L"", L"", L"Registro FirewallPolicy", L"");
    return make(L"sec.firewall", L"Firewall", off.empty() ? L"Attivo su tutte le reti" : L"Spento sulla rete " + off, L"Attivo",
                off.empty() ? Status::Ok : Status::Attention,
                off.empty() ? L"Il firewall di Windows blocca le connessioni in entrata non richieste." : L"Il firewall è spento su almeno un tipo di rete.",
                off.empty() ? L"" : L"Sicurezza di Windows → Firewall e protezione della rete: attivalo su ogni rete.",
                L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy (e criteri)", L"");
}

} // namespace

std::wstring short_cpu_name(const std::wstring& name)
{
    std::wstring s = name;
    for (const wchar_t* junk : { L"(R)", L"(TM)", L"(tm)", L"(r)" }) {
        for (size_t p; (p = s.find(junk)) != std::wstring::npos;)
            s.erase(p, wcslen(junk));
    }
    // "8-Core Processor", "12-Core Processor", "with Radeon Graphics" stay out of the short name.
    for (const wchar_t* tail : { L"-Core Processor", L" Processor" }) {
        const size_t p = s.find(tail);
        if (p != std::wstring::npos) {
            size_t start = p;
            if (std::wstring(tail) == L"-Core Processor")
                while (start > 0 && std::iswdigit(s[start - 1]))
                    --start;
            s.erase(start, p + wcslen(tail) - start);
        }
    }
    std::wstring out;
    for (wchar_t c : s)
        if (!(c == L' ' && (out.empty() || out.back() == L' ')))
            out += c;
    while (!out.empty() && out.back() == L' ')
        out.pop_back();
    return out;
}

std::wstring pc_display_name(const SystemSnapshot& s)
{
    auto placeholder = [](const std::wstring& v) {
        const std::wstring l = lower(v);
        return l.empty() || l.find(L"to be filled") != std::wstring::npos || l.find(L"system product name") != std::wstring::npos ||
               l.find(L"default string") != std::wstring::npos || l == L"all series" || l.find(L"o.e.m.") != std::wstring::npos ||
               l == L"system manufacturer";
    };
    auto brand = [](const std::wstring& m) {
        const std::wstring l = lower(m);
        if (l.find(L"asustek") != std::wstring::npos) return std::wstring(L"ASUS");
        if (l.find(L"micro-star") != std::wstring::npos) return std::wstring(L"MSI");
        if (l.find(L"gigabyte") != std::wstring::npos) return std::wstring(L"Gigabyte");
        if (l.find(L"asrock") != std::wstring::npos) return std::wstring(L"ASRock");
        if (l.find(L"hewlett") != std::wstring::npos || l == L"hp") return std::wstring(L"HP");
        if (l.find(L"dell") != std::wstring::npos) return std::wstring(L"Dell");
        if (l.find(L"lenovo") != std::wstring::npos) return std::wstring(L"Lenovo");
        const size_t sp = m.find_first_of(L" ,");
        return sp == std::wstring::npos ? m : m.substr(0, sp);
    };
    std::wstring maker = s.manufacturer, model = s.model;
    if (placeholder(model)) {
        maker = s.board_manufacturer;
        model = s.board_model;
    }
    if (placeholder(model))
        return L"Il tuo PC";
    if (placeholder(maker))
        return model;
    const std::wstring b = brand(maker);
    if (lower(model).find(lower(b)) != std::wstring::npos)
        return model;
    return b + L" " + model;
}

std::wstring device_error_text(int code)
{
    switch (code) {
    case 1: return L"Il dispositivo non è configurato correttamente.";
    case 3: return L"Il driver è danneggiato o il sistema ha poca memoria.";
    case 10: return L"Il dispositivo non riesce ad avviarsi: spesso driver sbagliato o vecchio.";
    case 12: return L"Risorse insufficienti: conflitto con un altro dispositivo.";
    case 14: return L"Serve un riavvio per far funzionare il dispositivo.";
    case 18: return L"I driver vanno reinstallati.";
    case 19: return L"Le informazioni di configurazione nel registro sono danneggiate.";
    case 21: return L"Windows sta rimuovendo il dispositivo.";
    case 22: return L"Il dispositivo è disattivato.";
    case 24: return L"Il dispositivo non è presente, non funziona o non ha tutti i driver.";
    case 28: return L"I driver del dispositivo non sono installati.";
    case 29: return L"Il dispositivo è disattivato nel firmware (BIOS).";
    case 31: return L"Il dispositivo non funziona correttamente: Windows non riesce a caricare il driver.";
    case 32: return L"Il driver (servizio) del dispositivo è disattivato.";
    case 37: return L"Il driver non è riuscito a inizializzarsi.";
    case 39: return L"Il driver è danneggiato o mancante.";
    case 43: return L"Windows ha fermato il dispositivo perché ha segnalato problemi.";
    case 48: return L"Il driver è bloccato perché noto per causare problemi.";
    case 52: return L"La firma digitale del driver non è verificabile.";
    default: return std::format(L"Gestione dispositivi segnala il codice {}.", code);
    }
}

std::wstring activation_error_text(uint32_t hr)
{
    switch (hr) {
    case 0xC004F213: return L"Codice 0xC004F213: Windows non ha trovato una licenza per questo hardware (di solito dopo il cambio della scheda madre o se la chiave OEM nel BIOS è di un'altra edizione).";
    case 0x803F7001: return L"Codice 0x803F7001: non c'è una licenza digitale per questo PC; serve una chiave o l'account Microsoft collegato alla licenza.";
    case 0xC004C003: return L"Codice 0xC004C003: i server di attivazione hanno rifiutato la chiave (bloccata o già usata).";
    case 0xC004F074: return L"Codice 0xC004F074: nessun server di attivazione raggiungibile (tipico delle licenze aziendali KMS).";
    case 0xC004C008: return L"Codice 0xC004C008: la chiave è già stata usata su troppi PC.";
    case 0xC004F050: return L"Codice 0xC004F050: la chiave non è valida.";
    default: return std::format(L"Codice 0x{:08X}.", hr);
    }
}

std::vector<CheckGroup> setup_checks(const SystemSnapshot& s)
{
    std::vector<CheckGroup> groups = {
        ram_group(s), cpu_group(s), gpu_group(s), disks_group(s), displays_group(s), network_group(s),
        firmware_group(s), devices_group(s), drivers_group(s), power_group(s), windows_group(s), gaming_group(s),
    };
    std::erase_if(groups, [](const CheckGroup& g) { return g.items.empty(); });
    return groups;
}

std::vector<CheckGroup> disk_health_checks(const SystemSnapshot& s)
{
    CheckGroup g{ L"disk-health", L"Dischi", {} };
    for (const auto& d : s.disks)
        g.items.push_back(disk_health_item(s, d));
    if (g.items.empty())
        return {};
    return { std::move(g) };
}

std::vector<CheckGroup> security_checks(const SystemSnapshot& s)
{
    CheckGroup protection{ L"protection", L"Protezione", {} };
    protection.items.push_back(antivirus_item(s));
    protection.items.push_back(firewall_item(s));
    protection.items.push_back(secure_boot_item(s));
    protection.items.push_back(tpm_item(s));
    protection.items.push_back(bitlocker_item(s));
    CheckGroup windows{ L"windows-state", L"Windows", {} };
    windows.items.push_back(activation_item(s));
    windows.items.push_back(update_item(s));
    windows.items.push_back(reboot_item(s));
    windows.items.push_back(restore_item(s));
    return { std::move(protection), std::move(windows) };
}

CheckCounts count_checks(const std::vector<CheckGroup>& groups)
{
    CheckCounts c;
    for (const auto& g : groups)
        for (const auto& i : g.items) {
            switch (i.status) {
            case Status::Ok: ++c.ok; break;
            case Status::Attention: ++c.attention; break;
            case Status::Warning: ++c.warning; break;
            case Status::Info: ++c.info; break;
            default: ++c.unknown; break;
            }
        }
    return c;
}

} // namespace md
