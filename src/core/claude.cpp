#include "core/claude.h"

#include "platform/strings.h"

namespace md {

std::string claude_md_for_report(const std::wstring& exe_path)
{
    const std::string exe = to_utf8(exe_path);
    return "# MegaDebloater: rapporto del PC\n"
           "\n"
           "Questa cartella è stata preparata da MegaDebloater, l'app che tiene Windows pulito e configurato.\n"
           "Rispondi sempre in italiano.\n"
           "\n"
           "## Cosa c'è qui\n"
           "\n"
           "- `report.md`: lo stato del PC letto dall'app (hardware, Windows, driver, salute con gli errori raggruppati, "
           "controllo di Sistema, stato del catalogo Debloat, programmi all'avvio, programmi installati, spazio pulibile). "
           "I dati che richiedono l'amministratore sono marcati «non letto: serve amministratore».\n"
           "\n"
           "## Come rigenerarlo\n"
           "\n"
           "Il rapporto è solo lettura e si può rifare in qualsiasi momento, anche per una sola sezione:\n"
           "\n"
           "```\n\"" + exe + "\" --report --out report.md\n"
           "\"" + exe + "\" --report --section salute\n```\n"
           "\n"
           "Sezioni: hardware, salute, sistema, catalogo, avvio, programmi, spazio, pulizia, riferimento, monitor. `--format json` per il JSON.\n"
           "\n"
           "## Regole\n"
           "\n"
           "- **Non applicare modifiche al sistema senza chiedere.** Leggi, spiega e consiglia; ogni modifica la fa l'utente "
           "dall'interfaccia di MegaDebloater, con anteprima e conferma, oppure la fai tu solo dopo il suo sì esplicito.\n"
           "- Non disattivare Windows Update, Defender o il firewall, non rimuovere servizi di sistema e non toccare "
           "`C:\\Windows\\System32`.\n"
           "- Spiega in parole semplici: cosa significa, quanto è grave, cosa conviene fare.\n";
}

std::string nvidia_mcp_json()
{
    return "{\n  \"mcpServers\": {\n    \"nvidia-app\": { \"type\": \"http\", \"url\": \"http://127.0.0.1:" + std::to_string(kNvidiaMcpPort) +
           "/mcp\" }\n  }\n}\n";
}

std::string claude_md_for_nvidia(const std::wstring& exe_path)
{
    const std::string exe = to_utf8(exe_path);
    return "# Ripulire la NVIDIA App\n"
           "\n"
           "Questa cartella è stata preparata da MegaDebloater. Rispondi sempre in italiano.\n"
           "\n"
           "## Obiettivo\n"
           "\n"
           "La NVIDIA App **resta installata**: l'utente la usa. Il compito è spegnere le funzioni che **non usa**, "
           "così l'app pesa meno e non mostra cose inutili. Niente altro.\n"
           "\n"
           "## Come procedere\n"
           "\n"
           "1. **Prima chiedi all'utente quali funzioni usa**: registrazione e Instant Replay, highlights, filtri e "
           "Dynamic Vibrance, modalità foto, overlay delle statistiche, ottimizzazione dei giochi, DLSS override, RTX HDR, "
           "G-Assist, funzioni per portatili, notifiche, avvio con Windows.\n"
           "2. Leggi lo stato attuale con gli strumenti MCP in sola lettura.\n"
           "3. **Proponi un piano** (cosa spegnere, cosa lasciare, perché) e applicalo **solo dopo il suo sì**.\n"
           "4. Alla fine riassumi cosa hai cambiato.\n"
           "\n"
           "## Strumenti\n"
           "\n"
           "Il server MCP `nvidia-app` (in `.mcp.json`) è quello locale della NVIDIA App. Gli strumenti utili al debloat sono pochi:\n"
           "\n"
           "- Instant Replay e highlights spenti: `nvapp_overlay_capture`;\n"
           "- filtri e Dynamic Vibrance spenti: `nvapp_overlay_configure_filters`;\n"
           "- overlay delle statistiche nascosto: `nvapp_overlay_configure_stats`;\n"
           "- lettura di stato, driver e giochi installati.\n"
           "\n"
           "Gli strumenti dell'overlay rispondono `overlay_not_available` se l'overlay è spento: in quel caso non c'è niente da fare lì.\n"
           "\n"
           "**Il resto non è esposto dal server** (condivisione dati, overlay generale, filtri di gioco e modalità foto, funzioni beta, "
           "G-Assist, avvio con Windows, notifiche). Per queste:\n"
           "\n"
           "- cerca dove la versione installata salva l'impostazione (`%LOCALAPPDATA%\\NVIDIA Corporation`, "
           "`%PROGRAMDATA%\\NVIDIA Corporation`, `HKCU`/`HKLM\\SOFTWARE\\NVIDIA Corporation`);\n"
           "- modificala solo se il formato è chiaro e con la NVIDIA App **chiusa**;\n"
           "- altrimenti di' all'utente esattamente dove cliccare nella NVIDIA App.\n"
           "\n"
           "## Mai toccare\n"
           "\n"
           "- il driver grafico e la sua installazione;\n"
           "- il Pannello di controllo NVIDIA;\n"
           "- il servizio `NVIDIA Display Container LS`;\n"
           "- PhysX;\n"
           "- l'audio HDMI/DisplayPort.\n"
           "\n"
           "## Registro delle modifiche\n"
           "\n"
           "Scrivi **ogni** modifica in `changes.json` in questa cartella, prima di farla, con il valore prima e dopo:\n"
           "\n"
           "```json\n"
           "[\n"
           "  { \"quando\": \"2026-12-06 22:40\", \"cosa\": \"Instant Replay\", \"come\": \"mcp nvapp_overlay_capture\", "
           "\"prima\": \"acceso\", \"dopo\": \"spento\" }\n"
           "]\n"
           "```\n"
           "\n"
           "Se il file c'è già, aggiungi in fondo. Per annullare, l'utente ti richiama in questa cartella e chiede di rimettere i "
           "valori «prima» di `changes.json`.\n"
           "\n"
           "## Alla fine\n"
           "\n"
           "Chiedi all'utente se spegnere di nuovo il server per gli agenti IA: finché è acceso, qualsiasi programma in esecuzione "
           "sul PC può collegarsi alla NVIDIA App. Si spegne solo dall'interfaccia della NVIDIA App (Impostazioni › Funzionalità).\n"
           "\n"
           "## Rapporto del PC\n"
           "\n"
           "`report-hardware.md` contiene hardware e driver letti da MegaDebloater. Si rifà con:\n"
           "\n"
           "```\n\"" + exe + "\" --report --section hardware --out report-hardware.md\n```\n";
}

std::wstring prompt_nvidia()
{
    return L"Ripulisci la NVIDIA App seguendo CLAUDE.md.";
}

std::wstring safe_prompt(const std::wstring& prompt)
{
    std::wstring out;
    for (wchar_t c : prompt) {
        switch (c) {
        case L'"':
            out += L'\x00AB';  // «
            break;
        case L';':
            out += L',';
            break;
        case L'&':
            out += L'e';
            break;
        case L'|': case L'<': case L'>': case L'^': case L'%': case L'\r': case L'\n': case L'\t':
            out += L' ';
            break;
        default:
            out += c;
        }
    }
    // «...» stays balanced enough for reading; the length is capped for the command line.
    if (out.size() > 400)
        out.resize(400);
    while (!out.empty() && (out.back() == L' ' || out.back() == L'\\'))
        out.pop_back();
    return out;
}

std::wstring terminal_arguments(const std::wstring& dir, const std::wstring& claude, const std::wstring& prompt)
{
    return L"-d \"" + dir + L"\" \"" + claude + L"\" \"" + safe_prompt(prompt) + L"\"";
}

std::wstring cmd_arguments(const std::wstring& claude, const std::wstring& prompt)
{
    return L"/k \"\"" + claude + L"\" \"" + safe_prompt(prompt) + L"\"\"";
}

std::wstring headless_cmd_arguments(const std::wstring& claude, const std::wstring& prompt)
{
    return L"/d /s /c \"\"" + claude + L"\" -p \"" + safe_prompt(prompt) +
           L"\" --output-format json --allowedTools \"Read,Glob,Grep,WebSearch,WebFetch\" > risposta.tmp 2> errori.txt"
           L" & move /y risposta.tmp risposta.json > nul & echo fine> fine.txt\"";
}

std::wstring prompt_overview()
{
    return L"Leggi report.md e dimmi in breve come sta il PC: cosa va bene, cosa conviene sistemare e in che ordine.";
}

std::wstring prompt_health()
{
    return L"Leggi report.md e spiegami gli errori della sezione Salute: cosa significano, quanto sono gravi e cosa devo fare.";
}

std::wstring prompt_health_group(const std::wstring& group_title)
{
    return L"Leggi report.md e spiegami il gruppo «" + group_title + L"» della sezione Salute: cosa significa e cosa devo fare?";
}

std::wstring prompt_system()
{
    return L"Leggi report.md e spiegami le voci da sistemare e gli avvisi della sezione Sistema: cosa cambierebbero e cosa conviene fare.";
}

} // namespace md
