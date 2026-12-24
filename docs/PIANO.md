# Piano di sviluppo: MegaDebloater

Documento di consegna per l'agente che svilupperà **MegaDebloater**, l'app di Francesco per tenere Windows pulito e senza bloat. Contiene: obiettivi e principi, i PC su cui girerà, l'analisi dell'app di riferimento, le decisioni tecniche già prese, le specifiche di ogni sezione, le regole di sicurezza e le tappe di sviluppo con i criteri di accettazione.

Lingua dell'interfaccia: **italiano**. Lingua del codice e dei commenti: **inglese**.

---

## 1. Obiettivo

Francesco vuole costruirsi, con Claude, un programma Windows semplice per **tenere il PC pulito, senza bloat e configurato bene**. L'idea viene da un video del canale YouTube Prodigeek, che mostrava un'app di questo tipo creata con Claude. Si riprendono funzioni, flussi e stile di quell'app, con le modifiche di questo piano.

Principi guida, in ordine di importanza:

1. **Niente cambia senza conferma.** Ogni azione mostra un'anteprima di cosa cambia.
2. **Tutto si può annullare.** Le impostazioni del catalogo hanno un interruttore: spento = come Windows. Prima di ogni modifica l'app salva i valori di prima in un **file di ripristino** `.reg` (doppio clic per rimetterli, anche senza l'app).
3. **Linguaggio semplice, dettaglio tecnico a portata di mano.** Ogni voce spiega in italiano cosa significa e cosa fare. Espandendola si vede sempre il dettaglio tecnico: chiave di registro, comando, servizio, valore letto.
4. **Non deve diventare bloat a sua volta.** Nessuna telemetria, nessun servizio o processo in background, nessuna attività pianificata, nessuna notifica, nessun avvio automatico, nessun aggiornamento automatico. Si apre, si usa, si chiude.
5. **Semplice, leggera e portabile.** Un solo `.exe` di pochi MB, senza installazione né runtime. I dati stanno accanto all'eseguibile. Chi preferisce ha anche un Setup (`installer/`), che lo mette in una cartella dell'utente dove i dati possono stargli accanto.
6. **Funziona su qualsiasi PC Windows, per utenti esperti.** Non verrà pubblicata: la usano Francesco e al massimo qualche amico esperto come lui, sul proprio PC e con il proprio account amministratore. Chi la usa va considerato un **utente esperto come Francesco**: niente funzioni nascoste "per sicurezza", niente semplificazioni pensate per principianti. Nessun valore scritto nel codice per un solo PC: l'app legge a fondo il sistema in uso (sezioni 2.2 e 5.6).
7. **Visione d'insieme completa.** Le liste di modifiche e app da togliere mostrano **tutte** le voci del catalogo, anche quelle già applicate (ad esempio da Rufus): compaiono con l'interruttore già acceso e lo stato "attiva".
8. **Meno Microsoft possibile, se lo si sceglie.** Il catalogo permette di togliere quasi tutte le app Microsoft, Store e Xbox compresi (sezione 5.7). Le voci consigliate a tutti restano preselezionate; il resto lo sceglie l'utente.

---

## 2. I PC su cui girerà

### 2.1 PC principale: SparkyTron Max (sviluppo e primo collaudo)

| Componente | Modello |
|---|---|
| CPU | AMD Ryzen 7 7800X3D |
| Scheda madre | Gigabyte B850M EAGLE WIFI6E ICE, BIOS F10e. LAN Realtek 2.5GbE, Wi-Fi 6E Realtek RTL8852CE, BT 5.3, audio Realtek |
| RAM | Patriot Viper Venom DDR5 2×16 GB 6400 CL32 (PVV532G640C32K), EXPO attivo |
| GPU | ASUS Dual RTX 5060 Ti 16 GB, Resizable BAR attivo |
| SSD | Netac NV7000-t 1 TB NVMe (unico disco interno) |
| Monitor | LG 34WP75CP, 3440×1440 a 160 Hz in DisplayPort (HDMI max 100 Hz) |

Software: **Windows 11 Pro** installato pulito con **Rufus** (account locale, raccolta dati disattivata, BitLocker automatico disattivato, "QoL improvements" attivo). Driver chipset AMD, Realtek e NVIDIA installati a mano.

Stato noto, utile per verificare la tappa M1:

- **Attivazione di Windows non riuscita**: errori 0xC004F213 e 0x803F7001 (licenza OEM). L'app deve mostrare chiaramente lo stato di attivazione.
- Eventi **innocui** da riconoscere come tali:
  - `Kernel-Power 41` con `BugcheckCode = 0` e `PowerButtonTimestamp = 0`: spegnimenti dall'interruttore;
  - `disk` 51 su un `\Device\HarddiskN` che corrisponde a una chiavetta USB: chiavetta tolta senza espellerla.
- Nessun errore WHEA.

### 2.2 Altri PC (requisiti di compatibilità)

L'app deve funzionare bene anche su PC che Francesco non conosce, usati da persone esperte come lui. Regole per l'agente:

- **Sistema**: solo Windows 11 (23H2 e successivi). **Windows 10 non è supportato** (deciso, sezione 10): nessuna voce del catalogo né controllo pensati per Windows 10. Ogni voce del catalogo può avere `minBuild`/`maxBuild`: le voci non valide per la build in uso non si mostrano.
- **Hardware generico**:
  - CPU Intel o AMD, X3D o no;
  - GPU NVIDIA, AMD, Intel, anche più di una;
  - più monitor;
  - **portatili**: impostazioni di energia sia a corrente sia a batteria (valori AC e DC); stato della batteria informativo.
- **Lingue e account**:
  - Windows in qualsiasi lingua: eventi riconosciuti da provider e numero, mai dal testo; gruppi e utenti riconosciuti dal SID, mai dal nome;
  - account locali e account Microsoft;
  - chi usa l'app ha un account amministratore (deciso). Il caso di un account standard che si eleva con la password di un altro amministratore non va gestito: l'app si limita a mostrare un avviso se l'account dell'app è diverso da quello collegato.
- **OneDrive in uso**: se Desktop, Documenti o Immagini sono spostati dentro OneDrive, la disinstallazione mostra un avviso esplicito con l'elenco delle cartelle coinvolte e dei file solo online (sezione 5.7).
- **Solo x64.** Sui PC con processore ARM l'exe gira in emulazione: non è un obiettivo da testare.
- **Exe non firmato**: SmartScreen e alcuni antivirus lo segnaleranno; accettato.
- **Versione dell'app** visibile in Impostazioni e nel rapporto. Gli aggiornamenti si distribuiscono come nuovo exe.

---

## 3. Analisi dell'app di riferimento (dagli screenshot)

L'app del video ("Pulizia PC") sembra scritta in C#/WPF. **Non** se ne replica l'architettura: si riprendono funzioni, flussi e stile.

L'app di riferimento ha una "versione semplice" (finestra stretta con un riassunto) e una "versione completa". **MegaDebloater ha solo la versione completa**: finestra con barra laterale, voci Panoramica, Pulizia, Spazio, Programmi, Salute, Posta, Sistema, Debloat; in basso Impostazioni. Niente puntine. La pagina «Primo avvio» del riferimento è divisa in due (decisione di dicembre 2026): **Sistema** (controllo del PC e correzioni, senza schede) e **Debloat** (catalogo e programmi all'avvio, a schede per argomento). Niente pagina Cronologia (decisione di dicembre 2026): gli esiti si vedono sul momento e restano nel log.

### Pagine viste

- **Panoramica**:
  - modello del PC, "Ultima analisi: oggi alle 18:08", pulsante **Analizza di nuovo**;
  - sezione **Dischi**: una barra a segmenti per disco (C: NVMe, D: NVMe, E: USB) con legenda colori:
    - file tuoi = blu;
    - Windows e programmi = grigio;
    - si può togliere = giallo;
    - libero = tratteggiato;
  - etichette dentro i segmenti grandi e una riga di dettaglio (file personali, Windows e programmi, dati dei programmi, riservato a Windows, altre cartelle, "148 GB si possono togliere: Cestino e altre 12 voci");
  - sezione **Sezioni**: una riga per pagina con riassunto e numero a destra;
  - piè di pagina "Niente viene cancellato senza la tua conferma".
- **Primo avvio**:
  - "4 voci da sistemare · 11 già a posto su 22", pulsanti **Rileggi** e **Applica le 4 voci scelte**;
  - schede **Controllo del PC** e **App preinstallate e impostazioni**;
  - gruppi Energia, Memoria e BIOS, Schermo, Aggiornamenti e driver;
  - ogni riga ha:
    - casella (solo per voci applicabili);
    - pallino di stato (verde = a posto, arancio = da sistemare, grigio = informativo);
    - nome;
    - valore attuale → valore proposto;
    - freccia per espandere.
- **Dialogo di conferma** "Applicare questa impostazione?":
  - "3 valori di Windows possono cambiare.";
  - elenco prima → dopo;
  - nota sul file di ripristino: doppio clic per rimettere tutto com'era; per le voci del catalogo basta anche spegnere l'interruttore;
  - pulsanti Annulla / Applica.
- **Dialogo** "Togliere e installare?":
  - "Power Automate — Viene tolta per il tuo utente";
  - nota sulla reinstallazione e sui tempi;
  - pulsanti Annulla / Procedi.
- **Programmi**:
  - "87 programmi installati · 6 partono all'accensione";
  - schede **Installati / Aggiornamenti / Avvio**, ricerca, totale occupato, ordinamento per Dimensione/Nome/Data;
  - righe con nome, editore, versione, etichetta "App dello Store", data, dimensione, **Disinstalla**, freccia per i dettagli.
- **Salute**:
  - "Niente di grave · 6 cose da guardare", schede **Errori / Dischi / Sicurezza e aggiornamenti**;
  - errori degli ultimi 30 giorni raggruppati per causa;
  - ogni gruppo ha pallino, titolo semplice, "N volte · l'ultima il …" e una **mini-timeline a 30 tacche**;
  - espandendo un gruppo:
    - **Cosa significa**;
    - **Cosa fare**;
    - **Apri la cronologia di affidabilità**;
    - eventi grezzi **Dal registro di Windows**.
- **Posta**:
  - casella Gmail collegata; "L'analisi legge le intestazioni delle mail, mai il testo";
  - periodo 3/6/12 mesi, **Analizza la posta**;
  - risultato tipo "206 iscrizioni tra 600 mittenti · 2.570 mail mai aperte su 4.292";
  - filtro **Solo iscrizioni**, azioni di gruppo **Disiscrivi / Nel cestino / Blocca**;
  - per ogni mittente: percentuale di mail aperte, ultima mail, tipo di disiscrizione, barra aperte/mai aperte, numero di mail e MB;
  - conferma con l'elenco dei metodi e la nota che una disiscrizione non si annulla.

### Stile visivo

- **Solo tema scuro**, stile Fluent di Windows 11:
  - sfondo quasi nero;
  - schede con angoli arrotondati e bordi sottili.
- Colori:
  - accento blu per i pulsanti primari;
  - **giallo/arancio** per "si può togliere" e per gli stati da guardare;
  - verde per "a posto".
- Numeri importanti grandi.
- Testi brevi, in seconda persona, tono gentile.

---

## 4. Decisioni tecniche

### Linguaggio e interfaccia: C++20 + Win32 + Dear ImGui (DirectX 11)

- **C++20** compilato con **MSVC** dei **Build Tools for Visual Studio 2026** (solo strumenti a riga di comando, niente IDE), usato da VSCodium e CMake.
  - **CRT statica** (`/MT`): un solo `.exe`, nessuna DLL o runtime da installare.
- **Win32 + DirectX 11** per la finestra, **Dear ImGui** per l'interfaccia.
  - Barre dei dischi, mini-timeline, schede arrotondate e liste si disegnano con `ImDrawList`.
  - Lo stile degli screenshot si riproduce con un tema scuro personalizzato.
- **Font di sistema** caricati a runtime da `C:\Windows\Fonts`:
  - testo: Segoe UI Variable, con riserva Segoe UI;
  - icone: Segoe Fluent Icons, con riserva Segoe MDL2 Assets.
  
  Caricare i glifi italiani e i simboli usati (→, ·, …).
- **DPI**: per-monitor v2, scalare font e stile al cambio di DPI.
- **API Windows usate direttamente**:
  - registro (`Reg*`);
  - registro eventi (`EvtQuery`/`EvtRender` in XML);
  - WMI via COM;
  - energia: `PowerGetActiveScheme`/`PowerSetActiveScheme`, `PowerRead/WriteACValueIndex` e `DCValueIndex`;
  - schermo: `EnumDisplaySettingsEx`/`ChangeDisplaySettingsEx`, più `QueryDisplayConfig` per il tipo di collegamento (HDMI/DisplayPort);
  - Cestino: `SHQueryRecycleBin`/`SHEmptyRecycleBin`;
  - punti di ripristino: `SRSetRestorePointW`;
  - dischi: `IOCTL_STORAGE_QUERY_PROPERTY`;
  - pacchetti AppX: **C++/WinRT** `PackageManager`; per i pacchetti "provisioned" PowerShell nascosto;
  - HTTPS: **WinHTTP**;
  - IMAP su TLS (Posta): **Winsock** + **Schannel**;
  - cifratura delle password per le app: **DPAPI**.
- **Librerie esterne (decise)**, copiate in `third_party/` con versione fissata, niente package manager:
  - **Dear ImGui** (backend `imgui_impl_win32` + `imgui_impl_dx11`);
  - **nlohmann/json**;
  - **wil** (Windows Implementation Libraries, per handle e COM con RAII);
  - **doctest** per i test.
- **Comandi esterni** solo dove manca un'API comoda, con output catturato e senza finestre di console:
  - `winget` per gli aggiornamenti;
  - `nvidia-smi`, solo se presente, per Resizable BAR;
  - `powercfg` e `DISM`.

Alternative scartate:

| Alternativa | Perché no |
|---|---|
| C puro | COM, WinRT, Unicode, JSON e gestione errori molto più faticosi; Dear ImGui è C++ |
| Controlli Win32 nativi senza ImGui | Aspetto da Windows classico; lo stile scuro arrotondato richiederebbe disegno manuale con Direct2D |
| C# / .NET | Exe self-contained da decine di MB o dipendenza dal runtime .NET |
| Python, Electron | Pesanti, distribuzione scomoda |
| Rust + egui | Equivalente, scartato per preferenza di Francesco per il C++ |

Note per l'agente:

- usare `std::wstring` e le API `W` ovunque, con conversione in UTF-8 solo per ImGui e JSON;
- RAII per handle e COM con wil;
- moduli chiari;
- nessuna ottimizzazione prematura.

### Debloat: catalogo interno reversibile

**Non** si incorpora né si lancia Win11Debloat. L'app ha un **catalogo proprio, curato e reversibile**:

- Ogni voce è un oggetto dichiarativo con:
  - ID, titolo e spiegazione in italiano;
  - livello di rischio;
  - operazioni;
  - verifica dello stato;
  - valore predefinito di Windows.
- Prima di applicare, l'app **salva i valori attuali** (snapshot) nel file di ripristino (5.9). Ogni voce del catalogo ha un interruttore: acceso = la modifica, spento = il valore predefinito di Windows.
- Fonti di riferimento per chiavi e app:
  - **Win11Debloat** (Raphire, GitHub): verificare la licenza prima di riusare qualcosa e citarlo nei crediti;
  - per privacy e telemetria, le voci "consigliate" di **O&O ShutUp10++**.
- Criterio di inclusione:
  - **sì** alle modifiche più rischiose se hanno effetti tangibili (livello Avanzato);
  - **no** a quelle rischiose con effetti trascurabili;
  - sempre esclusi gli interventi che rompono sicurezza, aggiornamenti o programmi.

### Architettura

```
MegaDebloater/
├── CMakeLists.txt
├── CMakePresets.json         (preset "debug" e "release": MSVC + Ninja)
├── src/
│   ├── main.cpp              (avvio, riga di comando, elevazione, finestra Win32 + DX11 + ImGui, DPI)
│   ├── ui/                   (una vista per sezione + componenti: scheda, barra disco, timeline, dialogo di conferma, riga con casella e pallino)
│   ├── core/
│   │   ├── system_info       (CPU, GPU, RAM, BIOS, OS, dischi, monitor, batteria)
│   │   ├── cleanup           (categorie di pulizia, calcolo dimensioni, esecuzione)
│   │   ├── space             (scansione cartelle)
│   │   ├── programs          (installati, aggiornamenti winget)
│   │   ├── health            (registro eventi → gruppi per causa, dischi, sicurezza)
│   │   ├── setup             (Sistema: controlli e azioni)
│   │   ├── tweaks            (catalogo, programmi all'avvio, motore di applicazione, file di ripristino .reg)
│   │   ├── report            (rapporto per Claude Code, sezione 6)
│   │   └── mail              (Gmail via IMAP multi-casella, analisi intestazioni, disiscrizione)
│   └── platform/             (wrapper: registro, WMI, eventi, processi, HTTP, DPAPI)
├── data/catalog.json         (incorporato nell'exe come risorsa)
├── tests/                    (doctest: parser, classificatore eventi, motore tweak con registro finto)
├── third_party/              (imgui, nlohmann/json, wil, doctest)
└── docs/PIANO.md
```

- **Lavoro in background**: le analisi girano su thread separati (`std::jthread`); l'interfaccia non si blocca mai e a riposo non usa CPU (ridisegno solo su input o nuovi risultati).
- **Permessi (deciso)**: l'app usa sempre i diritti di amministratore, con **un solo avviso UAC all'apertura**.
  - Il manifest resta `asInvoker`.
  - All'avvio senza argomenti l'exe controlla se è elevato; se non lo è, si rilancia con `ShellExecuteEx` + `runas` ed esce.
  - Così la modalità rapporto (`--report`, sezione 6) gira senza elevazione e Claude Code la può lanciare senza finestre UAC.
- **Portabilità**:
  - i dati stanno **solo** in `MegaDebloater_data\` accanto all'exe: `ripristino\` con i file di ripristino, `settings.json`, `reference.json`, `logs\`, `mail\` con le password per le app cifrate DPAPI, `claude\`;
  - se la cartella non è scrivibile, l'app lo dice all'avvio e chiede di spostare l'exe: nessuna cartella di riserva;
  - nessuna scrittura nel registro per le impostazioni dell'app.
- **Rete**: nessuna connessione automatica. Solo winget, Gmail e link aperti nel browser, sempre su azione dell'utente.
- **Scansioni**: `FindFirstFileExW` + `FIND_FIRST_EX_LARGE_FETCH`, senza seguire junction e collegamenti simbolici.

---

## 5. Specifiche per sezione

Tutte le azioni che modificano qualcosa passano per il flusso standard:

1. anteprima;
2. conferma;
3. file di ripristino con i valori di prima (impostazioni di Windows);
4. punto di ripristino, se previsto;
5. esecuzione;
6. esito sul momento e nel log.

### 5.1 Panoramica

- Modello del PC (`Win32_ComputerSystem`/`Win32_BaseBoard`), CPU, GPU (escluse quelle disattivate), RAM totale, versione di Windows (`DisplayVersion` e build), portatile o fisso (`Win32_SystemEnclosure.ChassisTypes` + presenza batteria).
- Dischi:
  - `Win32_LogicalDisk` per lo spazio;
  - `MSFT_PhysicalDisk` per tipo, bus (NVMe/SATA/USB) e modello.
- Barra a segmenti per disco:
  - file personali;
  - Windows e programmi;
  - dati dei programmi;
  - riservato a Windows (paging, ibernazione, punti di ripristino, `WinSxS` stimato);
  - si può togliere;
  - libero.
- Riassunto di ogni sezione con numero, ultima pulizia, "Niente viene cancellato senza la tua conferma".

### 5.2 Pulizia

| Categoria | Percorso / metodo | Default |
|---|---|---|
| File temporanei utente e di sistema | `%TEMP%`, `C:\Windows\Temp` (saltare i file in uso) | Selezionata |
| Cache di Windows Update | `C:\Windows\SoftwareDistribution\Download` (fermare e riavviare `wuauserv`) | Selezionata |
| Cache di Ottimizzazione recapito | `Delete-DeliveryOptimizationCache` | Selezionata |
| Miniature | `%LOCALAPPDATA%\Microsoft\Windows\Explorer\thumbcache_*` | Selezionata |
| Dump di arresti anomali | `C:\Windows\Minidump`, `MEMORY.DMP`, `LiveKernelReports`, `%LOCALAPPDATA%\CrashDumps` | Da rivedere (servono per diagnosticare le schermate blu) |
| Resti degli installer driver | `C:\AMD`, `C:\NVIDIA`, `C:\Intel` (cartelle estratte) | Selezionata |
| Cache shader | `%LOCALAPPDATA%\D3DSCache`, `NVIDIA\DXCache`, `GLCache`, `AMD\DxCache` | Da rivedere (si ricrea; i giochi possono scattare la prima volta) |
| Cache dei browser | **Rilevati automaticamente**: Edge, Chrome, Brave, Vivaldi, Opera (profili Chromium in `%LOCALAPPDATA%`/`%APPDATA%`) e Firefox (`profiles.ini`). Solo `Cache`/`Code Cache`/`GPUCache`, **mai** cookie, password o cronologia. Si mostrano solo i browser presenti; un browser aperto va chiuso prima | Da rivedere |
| Cache per sviluppatori | **conda** (`conda clean --all`, rilevando miniforge/miniconda/anaconda), **pip** (`pip cache purge`), **npm** (`npm cache clean --force`). Solo se lo strumento è presente | Da rivedere |
| Windows.old | `C:\Windows.old` | Da rivedere |
| Archivio componenti | `DISM /Online /Cleanup-Image /StartComponentCleanup` (lento) | Da rivedere |
| Cestino | `SHQueryRecycleBin`/`SHEmptyRecycleBin`, **scelto a parte** | Non selezionato |

Regole:

- mostrare il totale prima;
- saltare i file bloccati senza errori;
- riepilogo finale ("liberati X GB, Y file saltati perché in uso");
- percorsi esclusi configurabili in Impostazioni (Francesco ci aggiunge la cartella del progetto).

### 5.3 Spazio

- Scansione per disco delle cartelle più grandi, ad albero con barra proporzionale ("La tua cartella più grande è Desktop, 421 GB in 42.753 file").
- Clic per aprire in Esplora file. Nessuna cancellazione da qui.
- La lettura parte quando si apre la pagina (un disco alla volta, interrompibile), non segue junction e collegamenti e sfoltisce l'albero mentre legge: per ogni cartella restano le 40 voci più grandi e quelle sopra lo 0,2%, il resto diventa «altri N elementi». «La cartella più grande» scende dalla radice finché una cartella contiene almeno il 60% di quella sopra. I collegamenti fisici di Windows (WinSxS) possono far superare alla somma lo spazio usato: la pagina lo dice.

### 5.4 Programmi

- **Installati**:
  - fonti: chiavi Uninstall in `HKLM` e `HKCU` (incluso `WOW6432Node`) più i pacchetti AppX dell'utente; nascosti i componenti di Windows (`SystemComponent`), gli aggiornamenti (`ParentKeyName`), i framework e i pacchetti di sistema;
  - dimensione da `EstimatedSize` o calcolata sulla cartella (quella dichiarata o, se manca, quella del programma di disinstallazione);
  - etichetta "App dello Store"; ricerca, ordinamento per Dimensione/Nome/Data;
  - non si tolgono da qui: App Installer e il sorgente di winget, Sicurezza di Windows, codec, runtime, componenti della shell, WebView2; Edge e OneDrive solo dal livello Avanzato di Debloat. Runtime (Visual C++, .NET) e driver: avviso nella conferma.
- **Disinstallazione completa, per tutto il PC** (decisione di dicembre 2026), sempre dopo conferma e punto di ripristino verificato (5.9):
  - programmi classici: si apre il loro programma di disinstallazione (`UninstallString`; per Windows Installer `MsiExec /X{codice}`), l'app aspetta che finiscano lui e i processi che avvia (Job object), poi controlla che la chiave Uninstall sia sparita;
  - **residui**: poi cerca, in sola lettura, la cartella di installazione rimasta, le cartelle con il nome esatto del programma (anche sotto quella dell'editore) in Program Files, ProgramData e nell'AppData di **tutti i profili**, e le chiavi con lo stesso nome in `SOFTWARE` della macchina e degli utenti collegati. Mai nomi generici, mai cartelle che contengono un altro programma installato o stanno dentro la sua cartella. L'elenco, con le dimensioni e una casella per voce, si conferma a parte: le cartelle si cancellano con il motore della Pulizia (file in uso saltati, collegamenti non seguiti), le chiavi finiscono prima in un file di ripristino;
  - app dello Store: tolte **per tutti gli utenti** (`RemoveForAllUsers`, ogni versione installata) e **de-provisioning** (`DeprovisionPackageForAllUsersAsync`), così non tornano per gli account nuovi né con gli aggiornamenti di Windows; Windows cancella anche i loro dati.
- **Aggiornamenti**:
  - `winget upgrade`, solo quando si preme «Cerca aggiornamenti» (niente rete in background); la tabella si legge dalle posizioni delle colonne sopra la riga di trattini, perché le intestazioni sono nella lingua di Windows;
  - aggiornamento singolo o di tutti, con conferma e avanzamento (`--exact --silent`, accordi accettati); App Installer per ultimo, perché è winget stesso.
- I programmi all'avvio sono nella sezione **Debloat**, scheda **Avvio** (5.7).
- Avviso "N app arrivate con Windows si possono togliere" collegato al catalogo (5.7).

### 5.5 Salute

**Errori** (registri System e Application, ultimi 30 giorni, raggruppati per causa con timeline a 30 tacche). Riconoscimento per provider e ID evento, mai per testo:

| Gruppo | Eventi | Classificazione |
|---|---|---|
| Schermata blu | `BugCheck` 1001, codice esadecimale + nome (tabella dei codici più comuni: 0x9F, 0x133, 0x124, 0x1E, 0x50, 0xA, 0x116…) | Da guardare |
| Spegnimenti improvvisi | `Kernel-Power` 41: leggere `BugcheckCode` e `PowerButtonTimestamp` dall'XML | BugcheckCode 0 e pulsante 0 → "spegnimento dall'interruttore o mancanza di corrente", **innocuo se raro**. BugcheckCode diverso da 0 → collegare alla schermata blu |
| Errori hardware | `WHEA-Logger` | Da guardare sempre |
| Blocchi del driver video | `Display` 4101, `nvlddmkm`, `amdkmdag`, `igfx` | Da guardare |
| Errori di disco | `disk` 7/51/153/157, `stornvme`, `storahci`, `Ntfs` | Mappare `\Device\HarddiskN` al disco fisico. **USB → "chiavetta tolta senza espellerla", innocuo.** Disco interno → da guardare |
| Servizi che non partono | `Service Control Manager` 7000/7001/7009/7023/7031/7034 | Da guardare se ripetuti |
| Servizi disattivati cercati da Windows | SCM 7000 su servizi in stato Disabled | **Innocuo** (effetto del debloat) |
| Bluetooth | `BTHUSB`, `BTHPORT` | Da guardare |
| Punti di ripristino e copie | `VSS`, `SPP`, `SystemRestore` | Da guardare |
| Programmi che si chiudono | `Application Error` 1000, `Application Hang` 1002 | Informativo |
| Aggiornamenti non riusciti | `AppXDeployment-Server`, `WindowsUpdateClient` 20 | Informativo |
| Altri | `DistributedCOM` 10016 e simili | Innocuo, raggruppato |

Ogni gruppo ha:

- "Cosa significa";
- "Cosa fare";
- gli eventi grezzi;
- il pulsante "Apri la cronologia di affidabilità" (`perfmon /rel`);
- il pulsante **"Chiedi a Claude"** (sezione 6).

**Dischi**:

- `MSFT_PhysicalDisk.HealthStatus` + `MSFT_StorageReliabilityCounter` (usura %, ore di accensione, errori);
- avviso se l'usura supera l'80% o ci sono errori.

**Sicurezza e aggiornamenti**:

- Defender (`MSFT_MpComputerStatus`) o antivirus di terze parti (`root\SecurityCenter2`), firewall;
- Secure Boot, TPM (`Win32_Tpm`);
- BitLocker e crittografia del dispositivo (`Win32_EncryptableVolume`), incluso lo stato "in attesa di attivazione";
- **attivazione di Windows** (`SoftwareLicensingProduct` con `PartialProductKey` non nullo: `LicenseStatus`, canale OEM/Retail/Volume):
  - spiegazione dei codici comuni (0xC004F213, 0x803F7001, 0xC004C003);
  - apertura di Impostazioni → Attivazione;
- Windows Update: ultimo aggiornamento installato, riavvio in sospeso.


**Quando un problema è risolto (decisione di dicembre 2026).** Un gruppo non resta giallo o arancione per 30 giorni dopo che il problema è sparito:

- **avvisi** (gialli): se non è più successo da quando Windows è partito, e il PC è acceso da almeno 30 minuti, il gruppo diventa verde, «Risolto», con la data dell'avvio;
- **da guardare** (arancioni: schermate blu, dischi, WHEA…) possono ripetersi a distanza di giorni, quindi un riavvio non basta: diventano verdi solo con **«Segna come risolto»** (salvato in `settings.json`, «Non è risolto» lo toglie);
- in entrambi i casi, se succede di nuovo il gruppo torna subito del suo colore; il grafico dei 30 giorni resta;
- gli eventi datati dopo l'ora attuale (orologio del PC andato avanti) contano ma non decidono «l'ultima volta».

### 5.6 Sistema: controllo capillare del PC

Pagina **Sistema** nella barra laterale, senza schede: il controllo del PC, le correzioni applicabili e il riferimento.

Il controllo legge **a fondo il sistema in uso**. Ogni valore viene confrontato con ciò che quell'hardware specifico può fare: la velocità nominale di **quei** moduli RAM, la frequenza massima di **quel** monitor, il collegamento PCIe massimo di **quella** scheda video. Non si confronta con valori generici o scritti nel codice.

Ogni voce mostra:

- valore attuale e valore atteso per quell'hardware;
- pallino di stato (verde = a posto, arancio = da sistemare, giallo = avviso, cioè meno urgente di «da sistemare» (per esempio un driver non installato per una funzione opzionale), grigio = informativo);
- casella, se è applicabile da qui; altrimenti istruzioni precise con il percorso (anche nel BIOS, quando è lì che si cambia) e link alla pagina giusta;
- espandendo la voce, la fonte tecnica del dato (classe WMI, chiave, comando).

| Gruppo | Cosa si legge | Fonte | Quando è da sistemare |
|---|---|---|---|
| **RAM** | Per ogni modulo: produttore, codice modello, capacità, slot (`DeviceLocator`/`BankLabel`), velocità configurata e nominale, tensione configurata | `Win32_PhysicalMemory` (`ConfiguredClockSpeed`, `Speed`, `PartNumber`, `ConfiguredVoltage`); velocità nominale ricavata anche dal codice modello quando `Speed` riporta solo il JEDEC | Velocità configurata sotto la nominale → "XMP/EXPO spento", con il percorso nel BIOS. Moduli in slot sbagliati per il dual channel, moduli diversi tra loro |
| **CPU** | Modello, core/thread, frequenza massima raggiunta, boost attivo, virtualizzazione | `Win32_Processor`, impostazione "Modalità boost del processore" del piano attivo | Boost disattivato nel piano energetico; virtualizzazione spenta (informativo: serve a HVCI e alle macchine virtuali) |
| **Scheda video** | Per ogni GPU: modello, VRAM, driver (versione e data), **collegamento PCIe attuale e massimo** (generazione e linee), Resizable BAR, pianificazione con accelerazione hardware | `Win32_VideoController`, SetupAPI `DEVPKEY_PciDevice_CurrentLinkSpeed/Width` e `MaxLinkSpeed/Width`, `nvidia-smi -q` se NVIDIA, `HwSchMode` | Linee o generazione PCIe inferiori al massimo supportato da GPU e slot (scheda nello slot sbagliato, riser, BIOS); ReBAR spento dove verificabile |
| **Dischi** | Per ogni disco: modello, firmware, bus, **collegamento PCIe attuale e massimo** per gli NVMe, salute, usura, TRIM, stile di partizione (GPT/MBR) | `MSFT_PhysicalDisk`, `MSFT_StorageReliabilityCounter`, SetupAPI come sopra, `fsutil behavior query DisableDeleteNotify`, `MSFT_Disk.PartitionStyle` | NVMe a velocità di collegamento ridotta; TRIM spento; usura oltre l'80% |
| **Monitor** | Per ogni monitor: modello (EDID), risoluzione nativa, frequenza attuale e massima, tipo di collegamento, HDR supportato/attivo, VRR | `WmiMonitorID`, `EnumDisplaySettingsEx`, `QueryDisplayConfig` (tecnologia di uscita, advanced color) | Frequenza sotto la massima disponibile (applicabile da qui). In HDMI, nota se il monitor potrebbe andare più in alto in DisplayPort |
| **Rete** | Per ogni scheda: velocità di collegamento negoziata e massima; per il Wi-Fi standard e banda | `MSFT_NetAdapter` (`Speed`), `netsh wlan show interfaces` | Ethernet negoziata sotto il massimo della scheda (es. 100 Mbps su una 2.5GbE → cavo o porta) |
| **Firmware e sicurezza** | Produttore, versione e data del BIOS, UEFI, Secure Boot, TPM (versione e stato), VBS e Integrità della memoria, protezione DMA del kernel | `Win32_BIOS`, `Win32_Tpm`, `Win32_DeviceGuard`, registro `SecureBoot\State` | Secure Boot o TPM spenti; avvio in modalità legacy |
| **Dispositivi** | Tutti i dispositivi con problemi o senza driver | `Win32_PnPEntity` con `ConfigManagerErrorCode` diverso da 0 | Sempre da sistemare, con il codice d'errore spiegato |
| **Driver** | Scheda video, chipset, rete, audio, Bluetooth: versione e data | `Win32_PnPSignedDriver` | Informativo: "più vecchio di un anno" se lo è, link alla pagina del produttore. Nessuna versione scritta nel codice, nessun download automatico |
| **Energia** | Piano attivo e sue impostazioni principali; sospensione e spegnimento schermo (AC e, sui portatili, DC); ibernazione e Avvio rapido | Power API, `powercfg /a` | Piano consigliato **Bilanciato**. Sospensione e schermo: **mostra i valori attuali di sistema** e permette di cambiarli, nessun valore consigliato |
| **Windows** | Edizione, build, attivazione, BitLocker/crittografia, Protezione sistema e numero di punti di ripristino, file di paging, Windows Update, riavvio in sospeso | Come in 5.5 | Attivazione mancante; Protezione sistema spenta |
| **Gioco** | Modalità gioco | `GameBar\AutoGameModeEnabled` | Spenta |

#### Riferimento: "come deve essere il PC"

- Pulsante **"Salva come riferimento"**: registra in `reference.json` tutti i valori letti dal controllo, sul PC in cui gira l'app.
- Pulsante **"Confronta col riferimento"**: elenca ogni differenza rispetto allo stato salvato. Esempi:
  - RAM da 6400 a 4800 MT/s;
  - Resizable BAR spento;
  - Secure Boot spento;
  - GPU da PCIe 5.0 x8 a 4.0 x8;
  - monitor da 160 a 60 Hz;
  - nuova versione del BIOS.
  
  Se non ci sono differenze, mostra "Tutto come previsto".
- Serve soprattutto **dopo un aggiornamento del BIOS** (che riporta tutto ai valori di fabbrica), dopo un aggiornamento grande di Windows o dei driver.
- Il riferimento appartiene a quel PC: se l'exe gira su un altro PC (modello diverso), l'app lo dice e propone di crearne uno nuovo.

Il catalogo non è qui ma nella sezione Debloat (5.7). Le voci del controllo che si sistemano da qui (piano energetico, boost, frequenza del monitor, TRIM, modalità gioco, Protezione sistema, sospensione e schermo) hanno la casella e passano dallo stesso motore, con il file di ripristino.

### 5.7 Debloat: catalogo e QoL

Sezione **Debloat** nella barra laterale, con una scheda per argomento:

| Scheda | Contenuto |
|---|---|
| **Avvio** | Programmi che partono all'accensione |
| **Start e barra** | Start, barra delle applicazioni, schermata di blocco |
| **Esplora file** | Estensioni, cartella iniziale, menu contestuale |
| **Privacy e telemetria** | Pubblicità, suggerimenti, telemetria |
| **IA** | Recall, Click to Do |
| **Gaming e input** | Registrazione dei giochi, mouse, tasti |
| **Sistema e aggiornamenti** | Ibernazione, spazio riservato, Windows Update |

- In alto, una scheda riassuntiva per tutta la sezione: "N consigliate da attivare · M attive su T · K programmi all'avvio", il pulsante che applica le scelte di tutte le schede, **Scegli le consigliate**, **Rileggi**, **File di ripristino** (apre la cartella `ripristino`).
- Ogni voce del catalogo ha **tre pallini d'impatto** (campo `impact`, da 0 a 3): quanto si nota l'effetto. Tre pieni = si nota molto, nessuno = superfluo. Il tooltip lo dice a parole.
- In fondo a ogni scheda, la **Zona pericolosa** (scheda rossa): le voci del livello Avanzato di quell'argomento.
- **Sincronizzate con Impostazioni.** Quando Windows ha un interruttore in Impostazioni per la stessa cosa, la voce scrive sia la chiave di quell'interruttore sia il criterio (es. telemetria: «Invia dati di diagnostica facoltativi» + `AllowTelemetry` nei criteri; feedback: «Frequenza del feedback: Mai» + criterio; widget della schermata di blocco). Se solo una parte dei valori è a posto (es. spento da Impostazioni ma senza criterio), la voce è **«in parte»**: interruttore spento, accendendolo si completano solo i valori mancanti. Eccezione: `TaskbarDa` (Widget sulla barra) è protetto da Windows (driver UCPD) e nessun programma può scriverlo; il criterio lo sostituisce e in Impostazioni l'interruttore sparisce.
- **Archivio della privacy di Impostazioni.** Alcuni interruttori della privacy (ID pubblicità, offerte personalizzate, input penna e digitazione, dati di diagnostica) Impostazioni li legge dal proprio archivio (`CPSS\Store\<nome>\Value`, in HKCU o HKLM) e ne copia il valore nella vecchia chiave. La voce scrive entrambi: scrivendo solo la vecchia chiave Impostazioni continuerebbe a mostrare lo stato precedente.
- **Stati equivalenti.** Quando Windows mostra spento anche un valore assente o un altro numero (es. offerte personalizzate: 0, 2 = scelto all'installazione, o assente), la voce li conta come applicati (`alsoMatches` nel catalogo) e risulta attiva come in Impostazioni; applicandola si scrive comunque il valore esplicito, salvato prima nel file di ripristino.
- **Rimando a Windows.** Ogni voce che ha lo stesso interruttore in Windows ha un'icona nella riga e, espandendola, il percorso («Impostazioni › Personalizzazione › Start › …») con il pulsante **Apri**. I collegamenti sono pagine di Impostazioni (`ms-settings:`), di Sicurezza di Windows (`windowsdefender://`) o un elenco chiuso di finestre classiche scritto nel codice (Opzioni cartella, Opzioni risparmio energia, Mouse, Protezione sistema, Gestione dispositivi, Servizi): il catalogo le nomina e non può far eseguire altro. Le voci senza interruttore in Windows (criteri, menu classico) lo dicono. Anche i controlli di Sistema e Salute hanno «Apri in Windows» dove esiste una pagina.
- **Cambiamenti fuori dall'app.** Mentre l'app è aperta, le chiavi di registro e le cartelle dietro ogni interruttore (Debloat, Avvio, correzioni di Sistema) sono sorvegliate con le notifiche di Windows (nessun controllo a intervalli, zero CPU a riposo), più un controllo quando si torna sull'app. A ogni notifica l'app rilegge i valori e li confronta con l'ultima lettura: se qualcosa è cambiato davvero (da Impostazioni, Gestione attività, regedit…) compare l'avviso «Qualcosa è cambiato fuori dall'app» con l'elenco, e **interruttori, «Applica» e correzioni restano bloccati finché non si preme «Ricarica»**. Subito prima di applicare l'app confronta un'ultima volta: se i valori non sono più quelli dell'anteprima, non applica niente.

**Scheda Avvio.**

- Fonti: `Run` dell'utente e della macchina (64 e 32 bit), cartelle Esecuzione automatica dell'utente e di tutti gli utenti, attività di avvio delle app dello Store.
- Interruttore acceso = parte all'accensione. Si cambia come Gestione attività: `Explorer\StartupApproved` (primo byte pari = acceso, dispari = spento) per `Run` e cartelle; `State` dell'attività per le app dello Store. Niente si cancella o si disinstalla; vale dal prossimo avvio.
- Nome, descrizione ed editore dalle informazioni di versione del programma (o dal pacchetto, per le app dello Store).
- I programmi sotto la cartella di Windows (es. l'icona di Sicurezza di Windows) e i driver di sistema vanno nella Zona pericolosa: spegnerli è una voce Avanzata.
- Le voci decise dai criteri di gruppo si mostrano ma non si cambiano.

Formato di ogni voce (`data/catalog.json`, incorporato nell'exe; ogni gruppo indica la sua scheda con `tab`):

```json
{
  "id": "start.disable-recommendations",
  "title": "Start senza consigli",
  "explanation": "Toglie dalla parte bassa di Start i file e le app consigliati.",
  "group": "start",
  "impact": 2,
  "risk": "low",
  "suggested": true,
  "advanced": false,
  "minBuild": 22621,
  "requiresAdmin": false,
  "operations": [
    { "type": "registry", "hive": "HKCU", "key": "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", "name": "Start_IrisRecommendations", "kind": "DWord", "value": 0 }
  ],
  "check": "all-operations-match",
  "windowsDefault": [
    { "hive": "HKCU", "key": "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", "name": "Start_IrisRecommendations", "deleteValue": true }
  ]
}
```

- `suggested`: consigliata a chiunque (stato "consigliata" se non applicata; la sceglie **Scegli le consigliate**).
- Le voci con `suggested: false` compaiono comunque, con l'interruttore spento e lo stato "come Windows": le sceglie l'utente.
- Pulsante **"Seleziona tutto"** per gruppo, per chi vuole il massimo.

**Comportamento della lista: visione d'insieme completa.**

- Si mostrano **sempre tutte** le voci, livello Avanzato compreso (tranne quelle non valide per la build in uso).
- **Interruttore acceso = modifica attiva / app tolta.**
- Stati delle voci:
  - già nello stato desiderato: interruttore acceso, "attiva";
  - da applicare: interruttore spento, "consigliata" se `suggested`, altrimenti "come Windows".
- Spegnendo l'interruttore di una voce attiva si propone il **ripristino del valore originale di Windows**.
- **App preinstallate (scheda «App», decisione di dicembre 2026)**: interruttore acceso = app tolta **per tutti gli utenti** e **de-provisionata** (non torna per gli account nuovi né con gli aggiornamenti di Windows). Un'app solo «preinstallata» per gli account nuovi conta come presente. Per rimetterla l'app **non usa mai winget con la sorgente `msstore`** (Francesco l'ha tolta apposta): apre la pagina dell'app nel Microsoft Store per nome del pacchetto (`ms-windows-store://pdp/?PFN=…`) e si preme «Ottieni»; se lo Store è stato tolto, prima si rimette lo Store (`wsreset -i`). Senza diritti di amministratore lo stato non si legge («non letta»).
- **winget senza il Microsoft Store** (voce normale): toglie la sorgente `msstore` di winget; spenta, la rimette con l'indirizzo predefinito.
- Contatore in alto ("4 voci da sistemare · 11 già a posto su 22").

**Contenuto** (verificare ogni chiave e ogni nome di pacchetto su Windows 11 attuale, indicando sempre il valore predefinito di Windows):

- **App preinstallate: bloat** (`suggested: true`):
  - Power Automate, Clipchamp, Microsoft News, Meteo, Solitaire, Suggerimenti/Get Help, Mappe, To Do, Family, Outlook (nuovo), Teams personale, Copilot;
  - Bing Search, Microsoft 365 (Office Hub), OneNote preinstallato, Collegamento al telefono, Dev Home, Film e TV, Feedback Hub.
- **App Xbox e giochi** (`suggested: false`, Francesco le toglie tutte):
  - Xbox, Xbox Game Bar, Xbox Identity Provider, Gaming Services, Xbox TCUI, Xbox Game Speech Window.
  - Insieme alla Game Bar si disattivano **GameDVR e la registrazione** (`AppCaptureEnabled = 0`, `GameDVR_Enabled = 0`), altrimenti Windows mostra il popup "ms-gamingoverlay" premendo Win+G o il tasto del controller.
  - Avviso: chi usa Game Pass o giochi del Microsoft Store ne ha bisogno.
- **App Microsoft utili** (`suggested: false`, si possono togliere):
  - Foto, Paint, Strumento di cattura, Registratore di suoni, Fotocamera, Allarmi e orologio, Sticky Notes, Assistenza rapida, Lettore multimediale, Calcolatrice, Blocco note, Terminale.
- **Mai rimovibili** (non compaiono nel catalogo):
  - App Installer (winget, serve all'app);
  - Sicurezza di Windows;
  - WebView2;
  - estensioni dei codec (HEIF, HEVC, VP9, WebP, AV1, Raw);
  - framework (VCLibs, UI.Xaml, .NET Native);
  - componenti di Start e della shell.
- **Start e barra**: consigli in Start, app consigliate, Bing/ricerca web in Start, Widget, pulsante Copilot, notizie nella schermata di blocco, suggerimenti e "fun facts".
- **Privacy e pubblicità**: tutti gli interruttori di Impostazioni › Privacy e sicurezza › Consigli e offerte (ex «Generale»), nello stesso ordine: ID pubblicità, elenco delle lingue, registro delle app avviate (`Start_TrackProgs`), contenuti suggeriti in Impostazioni, notifiche dell'account in Impostazioni (`SystemSettings\AccountNotifications`); poi offerte personalizzate (da 25H2; fino a 24H2 «Esperienze personalizzate», voce separata limitata per versione), consigli mentre usi Windows, proposte dopo gli aggiornamenti, app installate da sole, cronologia attività.
- **Telemetria**: livello minimo consentito (`AllowTelemetry = 1` su Pro; su Home il criterio è limitato), niente dati su penna e digitazione (Diagnostica e feedback › «Migliora l'input penna e la digitazione»), feedback richiesti mai.
- **Esplora file**: mostra estensioni, apri su "Questo PC", niente contenuti suggeriti.
- **Recall/AI**, se presenti nella build: disattivati; criterio che spegne Copilot; Paint e Blocco note senza funzioni IA (criteri ufficiali); servizio `WSAIFabricSvc` in manuale (Avanzato).
- **Aggiunte di dicembre 2026** (confronto con Win11Debloat e Rufus, verificate sul PC di sviluppo):
  - Start e barra: niente evidenziazioni della ricerca, niente ricerca nei contenuti cloud, «clic sull'icona: l'ultima finestra usata»;
  - Esplora file: senza «Home» e senza «Galleria» nel riquadro di spostamento (`HKCU\Software\Classes\CLSID\{…}\System.IsPinnedToNameSpaceTree = 0`);
  - privacy: niente servizi di localizzazione;
  - sistema e aggiornamenti: niente scambio di aggiornamenti con altri PC (Ottimizzazione recapito: `HKU\S-1-5-20\…\DownloadMode` + criterio), niente anteprime appena disponibili, niente app dei produttori installate da sole, spegnimento completo (niente Avvio rapido), niente attesa per i programmi all'avvio, niente Sensore memoria, niente crittografia automatica del disco (BitLocker; non decrittografa); Avanzato: niente riavvio automatico con un utente collegato;
  - telemetria, Avanzato: Segnalazione errori di Windows e attività pianificate di telemetria (i nomi cambiano tra le versioni: un'attività che manca conta come già a posto);
  - **Brave** (criteri in `HKLM\SOFTWARE\Policies\BraveSoftware\Brave`): senza criptovalute, VPN, Leo, News e Talk, dati di utilizzo.
- Nuovi tipi di operazione del motore: impostazione di un'app nel suo `settings.dat` (Strumento di cattura), attività pianificata, programma desktop (Edge, OneDrive). Il registro ammette `HKU` solo per `S-1-5-20` (NetworkService).

#### Riferimento delle impostazioni (aggiunto a dicembre 2026)

Come il riferimento di Sistema (5.6), ma per quello che gestisce MegaDebloater: dopo un aggiornamento di Windows dice cosa è cambiato.

- **«Salva come riferimento»** (scheda in cima a Debloat) scrive `MegaDebloater_data\riferimento-impostazioni.json`: per ogni voce del catalogo valida per la build lo stato (attiva, in parte, leggibile) e il valore di ogni passo come lo mostra l'anteprima; i programmi all'avvio con il loro interruttore; la versione di Windows (build e revisione).
- **Confronto automatico** a ogni lettura dello stato, senza pulsante: voci che non sono più attive (di solito un aggiornamento ha rimesso il valore di Windows), voci diventate attive, valori cambiati, programmi che ora partono all'avvio, nuovi o spariti. Se nel frattempo Windows si è aggiornato, lo dice. Le voci non leggibili e quelle nuove del catalogo non contano. Il numero di differenze compare anche nella riga Debloat della Panoramica.
- **«Rimetti come nel riferimento»** sceglie solo gli interruttori (voci e programmi all'avvio); la modifica passa dal solito «Applica» con anteprima, file di ripristino, punto di ripristino e seconda conferma per le voci Avanzate. I programmi nuovi all'avvio non si spengono da lì.
- «Salva di nuovo» chiede conferma prima di sostituire il riferimento.

#### Livello Avanzato

Sempre visibile, nella **Zona pericolosa** in fondo alla scheda del suo argomento. Le voci non sono mai preselezionate; compaiono accese solo se già attive. Prima di applicarle servono:

- un punto di ripristino **riuscito** (sezione 5.9);
- una seconda conferma con effetto, rischio e modo di tornare indietro per ogni voce.

| Voce | Effetto tangibile | Rischio / contro | Come si applica | Annullamento |
|---|---|---|---|---|
| Disinstalla **OneDrive** (scheda App) | Niente sincronizzazione in background né richieste di accesso | Si perde la sincronizzazione. Se Desktop, Documenti, Immagini o altre cartelle personali puntano dentro OneDrive (`User Shell Folders`) l'app **non procede** e dice quali sono e come riportarle in locale; la conferma ricorda i file solo online | `OneDriveSetup.exe /uninstall` (utente e `/allusers`) + criterio `DisableFileSyncNGSC` | Criterio tolto e pagina di download di OneDrive aperta |
| Disinstalla **Microsoft Edge** e i suoi resti (consentito nel SEE, scheda App) | Niente processi, collegamenti, richieste di diventare predefinito o "importazioni" da Edge | Restano per forza **WebView2** e il suo aggiornatore (`MicrosoftEdgeUpdate`), che servono ad altre app. L'app non procede se la regione (`DeviceRegion`, GeoID) non è nel SEE o se il browser predefinito (`UserChoiceLatest\ProgId`) è Edge | da Windows 11 24H2 il programma di disinstallazione di Edge esce con il codice 532 se non lo avvia Impostazioni; come in Win11Debloat (`Invoke-ForceRemoveEdge.ps1`) l'app scrive `HKLM\SOFTWARE\Microsoft\EdgeUpdateDev\AllowUninstall` (vista a 32 bit) e un `MicrosoftEdge.exe` vuoto in `%SystemRoot%\SystemApps\Microsoft.MicrosoftEdge_8wekyb3d8bbwe`, lancia `UninstallString --force-uninstall` **attraverso `cmd.exe` di System32** (il log `C:\Windows\SystemTemp\msedge_installer.log` mostra il motivo del 532: «Caller is not under windir… Not a Windows caller»: setup.exe accetta solo chi lo avvia da dentro `%windir%`) e poi toglie i due (solo se li ha creati lei); con le versioni recenti di Edge (verificato: Edge 158, Windows 11 26H2) questo non basta più, il log dice «Stable is not uninstallable for process» e accetta solo un «Windows caller» come Impostazioni: allora l'app scrive il codice e il log nel suo log, apre Impostazioni › App installate, dove si preme «Disinstalla», e chiede di riapplicare la voce; con Edge già tolto la voce toglie collegamenti rimasti (anche barra e «Tombstones»), valori di avvio automatico di Edge (Start, desktop, barra), pacchetto `Microsoft.MicrosoftEdge.Stable` e criterio di Edge Update che ne blocca la reinstallazione | Criterio tolto e microsoft.com/edge aperta |
| Togli il **Microsoft Store** | Meno Microsoft, niente aggiornamenti automatici delle app dello Store | Le app dello Store non si installano né si aggiornano più; le app tolte non si rimettono finché lo Store non torna | Sorgente `msstore` di winget tolta, poi il pacchetto `Microsoft.WindowsStore` tolto per tutti gli utenti e de-provisionato | `wsreset -i` (in background, qualche minuto) e la sorgente `msstore` rimessa con il suo indirizzo predefinito |
| Disattiva **ibernazione e Avvio rapido** | Libera circa il 40% della RAM su disco (`hiberfil.sys`); spegnimenti "veri" | Niente ibernazione; avvio da spento un po' più lento. Sui portatili: avvisare che si perde l'ibernazione a batteria scarica | `powercfg /h off` | `powercfg /h on` |
| Disattiva lo **spazio riservato** | Libera circa 7 GB | Aggiornamenti a rischio con disco quasi pieno: sconsigliato sotto i 50 GB liberi | `DISM /Online /Set-ReservedStorageState /State:Disabled` | `/State:Enabled` |
| Disattiva **Integrità della memoria** (HVCI) | Qualche percento di FPS in alcuni giochi | Meno protezione contro driver malevoli; alcuni anti-cheat la richiedono | `HypervisorEnforcedCodeIntegrity\Enabled = 0` + riavvio; stato reale da `Win32_DeviceGuard` | `Enabled = 1` + riavvio |
| **Escludi i driver da Windows Update** | Windows Update non sostituisce più i driver installati a mano | Driver da aggiornare a mano | `ExcludeWUDriversInQualityUpdate = 1` (Pro) | Valore eliminato |
| **Blocca la versione di Windows** | Niente aggiornamenti di funzionalità a sorpresa; la sicurezza continua | Nuove funzioni solo sbloccando | `TargetReleaseVersion`, `ProductVersion`, `TargetReleaseVersionInfo` (Pro) | Eliminare i tre valori |
| Disattiva il servizio **DiagTrack** | Telemetria minima anche lato servizio | Hub di Feedback e alcune diagnostiche non funzionano | Servizio su Disabilitato e fermato | Interruttore spento, o il file di ripristino (tipo di avvio di prima, vale dal riavvio) |

#### Esclusi: rischiosi con effetto trascurabile

- Disattivare SysMain.
- Tweak di rete (Nagle, TCP).
- `bcdedit` su HPET e timer.
- Disattivare il core parking.
- Piano "Prestazioni eccellenti".
- Disattivare la compressione della memoria o il file di paging.
- Disattivare le mitigazioni Spectre/Meltdown.
- Disattivare SmartScreen, UAC, Defender o Windows Update.
- Rimuovere WebView2.
- Pulitori di registro.

### 5.8 Posta (funzione obbligatoria, **più caselle**)

La sezione Posta è **sempre presente** nella barra laterale e deve essere **semplice da configurare** su qualsiasi PC.

**Collegamento semplice (deciso, dicembre 2026): IMAP con una password per le app.** Niente progetto Google Cloud né client OAuth: si collega una casella in un paio di minuti, senza scadenze.

Per aggiungere una casella l'app mostra tre passi brevi, con i testi nel catalogo (si correggono senza toccare il codice):

1. **Verifica in 2 passaggi attiva** sull'account Google (pulsante che apre la pagina): senza, Google non permette le password per le app.
2. **Crea la password per le app**: pulsante che apre `myaccount.google.com/apppasswords`; nome "MegaDebloater"; Google mostra un codice di 16 lettere.
3. **Inserisci indirizzo e codice** nell'app (gli spazi del codice si ignorano). L'app prova subito l'accesso e salva il codice cifrato.

- Se Google rifiuta l'accesso (password revocata o cambiata), l'app lo dice e chiede un nuovo codice per quella casella.
- Se IMAP è disattivato nelle impostazioni di Gmail, l'app lo spiega con il link alla pagina giusta.
- Gli account Google Workspace (es. università) possono non permettere le password per le app: l'app riporta il messaggio di Google.

**Più caselle Gmail.**

- Ogni casella ha la propria password per le app cifrata con DPAPI.
- Un selettore in alto sceglie una casella o "Tutte le caselle".
- Si aggiungono e si scollegano dalla sezione stessa o da Impostazioni. Scollegare cancella il codice dal PC; l'app ricorda di revocarlo anche su `myaccount.google.com/apppasswords`.

**Collegamento tecnico.** IMAP su TLS (`imap.gmail.com:993`) con Winsock e Schannel, certificato verificato da Windows. Estensioni Gmail: `X-GM-RAW` per la ricerca e le schede.

**Cosa legge l'app:**

- solo le intestazioni `From`, `Subject`, `List-Unsubscribe`, `List-Unsubscribe-Post` (con `BODY.PEEK`, che non segna le mail come lette), dimensione, data, stato letto/non letto e scheda: **mai il corpo**;
- l'analisi apre "Tutti i messaggi" in sola lettura (`EXAMINE`);
- l'app non invia mail.

**Analisi:**

- raggruppa per mittente: mail aperte (con il flag `\Seen`), ultima mail, dimensione, scheda (Principale, Promozioni, Aggiornamenti, Social, Forum);
- periodo 3/6/12 mesi, massimo 5.000 mail per casella (le più recenti);
- intestazioni lette a blocchi di 500 mail.

**Disiscrizione:**

- **RFC 8058 one-click** (POST HTTPS all'URL di `List-Unsubscribe` quando c'è `List-Unsubscribe-Post: List-Unsubscribe=One-Click`);
- altrimenti si mostra il link da aprire nel browser;
- mai link non HTTPS;
- conferma con l'elenco dei metodi.

**Azioni:**

- **Nel cestino**: sposta nel Cestino di Gmail le mail del mittente trovate nel periodo analizzato (recuperabili per 30 giorni).
- **Blocca**: con IMAP non si creano filtri Gmail. L'app ricorda i mittenti bloccati; dopo ogni analisi, se ci sono loro mail nuove, propone di spostarle nel cestino (sempre con conferma). Per un blocco anche ad app chiusa, un pulsante apre in Gmail la ricerca del mittente, da cui si crea il filtro.
- **Scollega la casella**.

### 5.9 Annullamento: interruttori, file di ripristino e punti di ripristino

Decisione di dicembre 2026: niente Cronologia con «Annulla le modifiche». Un sistema più semplice, come Win11Debloat:

- **Interruttori**: ogni voce del catalogo ha un interruttore. Acceso = la modifica; spento = rimette il valore predefinito di Windows (`windowsDefault` del catalogo), con la stessa anteprima e conferma.
- **File di ripristino**: prima di cambiare qualsiasi cosa, l'app legge i valori che stanno per cambiare e li scrive in `MegaDebloater_data\ripristino\<data ora> <titolo>.reg` (UTF-16 con BOM, come regedit). Se il file non si scrive, non cambia niente.
  - Doppio clic sul file → regedit rimette i valori di prima (conferma da amministratore per HKLM), anche senza l'app.
  - Un valore che prima non c'era viene cancellato; se l'app ha creato la sua chiave, il file cancella anche quella (una chiave vuota può contare: menu contestuale classico).
  - I servizi diventano il loro tipo di avvio nel registro (`Start`, `DelayedAutostart`): valgono dal riavvio.
  - Quello che un `.reg` non sa fare (ibernazione, spazio riservato, TRIM, piano e impostazioni di risparmio energia, Protezione sistema, frequenza del monitor) è scritto nel file come commento, con il comando da lanciare o dove cliccare.
  - L'esito di ogni applicazione mostra il nome del file e un pulsante per aprire la cartella; la scheda del catalogo ha il pulsante «File di ripristino».
- Le app tolte si reinstallano (5.7). I file cancellati non si recuperano: dirlo nella conferma. Le pulizie e le azioni della Posta finiscono nel log.
- **Punto di ripristino** prima di ogni gruppo di tweak o rimozione di app. Da gestire con attenzione:
  - su un'installazione pulita la **Protezione sistema è spesso spenta**: l'app lo rileva e propone di attivarla su C: (con conferma, 5–10% del disco);
  - Windows crea al massimo **un punto ogni 24 ore** (`SystemRestorePointCreationFrequency`, default 1440 minuti): l'app imposta il valore a 0 (DWORD in `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SystemRestore`) prima di crearlo; il valore di prima finisce nel file di ripristino;
  - dopo la creazione, l'app **verifica** che il punto esista davvero. Se manca, lo dice chiaramente e chiede se procedere senza; per il livello Avanzato non si procede.

### 5.10 Impostazioni

- Percorsi esclusi dalla pulizia.
- Categorie selezionate di default (caselle; in `settings.json` solo quelle cambiate rispetto al piano).
- Caselle Gmail collegate (aggiungi, scollega, nuovo codice) e mittenti bloccati (togli).
- Versione dell'app.

**Nessun** promemoria, attività pianificata, avvio automatico, notifica o aggiornamento automatico.

### 5.11 Monitor (aggiunto a dicembre 2026)

Cosa gira sul PC, quanto pesa e **come fermarlo a mano**. Decisione di Francesco: la sezione è **solo informativa**. L'app non ferma, non chiude e non disattiva niente da qui; per ogni voce spiega i passi e apre il punto giusto di Windows (Servizi, Utilità di pianificazione, Impostazioni › App › Avvio, App installate, Gestione attività) o la voce del Debloat che fa la stessa cosa con anteprima e annullamento.

- **Lettura**: tutti i processi (`NtQuerySystemInformation`: tempi di CPU, memoria privata, byte letti e scritti), percorso e pacchetto, finestre visibili, servizi in esecuzione con PID, tipo di avvio e programma, azioni delle attività pianificate, programmi all'avvio, permesso «in background» delle app dello Store, descrizione, editore e firma Authenticode dei file fuori da `C:\Windows`. Ogni 2 secondi con la pagina aperta, ogni 10 secondi altrimenti (pochi millisecondi). Sola lettura.
- **Gruppi**: per servizio (un `svchost` per servizio), per app dello Store, per file. Le app di sistema in `C:\Windows\SystemApps` si raggruppano per file (un pacchetto come `MicrosoftWindows.Client.CBS` contiene programmi diversi). WebView2 e simili contano per il programma che li ha aperti.
- **Classi**: *Essenziale* (lista fissa nel codice: nucleo, desktop, sicurezza, Windows Update; né il catalogo né Claude possono toglierla), *Di Windows o di un driver*, *Facoltativo*, *Consigliato fermarlo*, *Da valutare* (programmi che la base non conosce). Un processo con il nome di uno di Windows ma fuori dalla cartella di Windows è **sospetto**. La base di conoscenza è `monitor` in `data/catalog.json` (descrizione, consiglio, servizi, attività, voce del Debloat collegata, passi a mano), senza valori di un PC preciso.
- **Cosa lo fa ripartire**: servizio (e tipo di avvio), avvio di Windows, attività pianificata, app dello Store in background, programma che lo apre (non se è Windows stesso ad aprirlo).
- **«Cosa mi sta bloatando»**: classifica di cosa pesa di più (CPU media, memoria, disco; conta il doppio quello che lavora senza finestre). Periodi: *da quando è acceso il PC* (contatori di Windows dall'avvio di ogni processo, subito disponibile), *ultime 24 ore* e *ultimi 7 giorni* (storico dell'app per ore in `MegaDebloater_data\monitor\storico.json`, 14 giorni, registrato solo mentre l'app è aperta). Gli essenziali non compaiono. Possibile in futuro: la cronologia risorse di Windows (SRUM), 30 giorni anche ad app chiusa, se si trova un modo sicuro di leggerla.
- **Claude**: «Analizza con Claude» scrive `processi.md`, `storico.md` e `CLAUDE.md` in `MegaDebloater_data\claude\monitor` (il profilo utente diventa `%USERPROFILE%`) e avvia Claude Code **senza finestra e senza diritti di amministratore** (`claude -p`, strumenti solo `Read`, `Glob`, `Grep`, `WebSearch`, `WebFetch`); la risposta è un JSON con riassunto e un verdetto per riga (*ferma*, *facoltativo*, *lascia*, con motivo e passi a mano) che l'app mostra accanto alle righe. Un verdetto su un processo essenziale è ignorato. Ogni analisi consuma una parte del limite d'uso di Claude (prova del 7 dicembre 2026: 78 secondi, circa 0,55 $ equivalenti). «Parla con Claude» apre la conversazione nel terminale con gli stessi file.
- `--report --section monitor`: lo stesso elenco, in sola lettura.

---

## 6. Funzioni aggiuntive

1. **Classificatore di eventi intelligente**: le regole della 5.5 per distinguere spegnimenti dall'interruttore da crash ed errori USB da errori del disco interno.
2. **Integrazione con Claude Code**: l'app comunica con Claude Code in due modi, entrambi in **sola lettura**. Claude Code legge e consiglia; ogni modifica passa sempre dall'interfaccia con anteprima e conferma. Unica eccezione: il debloat della NVIDIA App (punto 3).
   - **Modalità rapporto da riga di comando**: `MegaDebloater.exe --report [--section <nome>] [--format md|json] [--out <file>]`.
     - Non apre finestre e non richiede elevazione.
     - Scrive su stdout, se l'exe è stato lanciato con l'output rediretto, oppure nel file indicato.
     - Contenuto:
       - versione dell'app;
       - hardware, Windows, driver;
       - salute: gruppi di errori con eventi grezzi recenti, dischi, sicurezza, attivazione;
       - stato del catalogo;
       - Sistema (controllo del PC);
       - programmi all'avvio;
       - spazio pulibile.
     - I dati che richiedono l'amministratore sono marcati "non letto: serve amministratore".
     - Il sottosistema resta Windows: usare `AttachConsole(ATTACH_PARENT_PROCESS)` o gli handle ereditati.
     - Così Claude Code può interrogare lo stato del PC in qualsiasi momento, anche durante lo sviluppo per verificare i dati letti.
   - **Pulsante "Chiedi a Claude"**: in Salute (per ogni gruppo di errori e in generale), in Sistema e in Panoramica.
     - Scrive il rapporto in `MegaDebloater_data\claude\report.md`, insieme a un `CLAUDE.md` che spiega cos'è il rapporto, come rigenerarlo con `--report` e la regola "non applicare modifiche al sistema senza chiedere".
     - Se trova Claude Code (`claude` nel PATH o in `%USERPROFILE%\.local\bin\claude.exe`), apre Windows Terminal in quella cartella con `claude "<domanda precompilata>"`, ad esempio "Leggi report.md e spiegami il gruppo «Blocchi del driver video»: cosa significa e cosa devo fare?".
     - Se Claude Code non è installato, il pulsante resta visibile ma spiega che Claude Code non è stato trovato e apre la pagina ufficiale di installazione. Nessun rapporto da mandare ad altri.
     - Il rapporto si costruisce nell'app con quello che ha già letto (analisi, Debloat, avvio, programmi, pulizia): è immediato e coincide con le pagine.
     - Claude Code non deve mai girare come amministratore: si avvia tramite la shell del desktop; se quella strada non riesce non si avvia niente (mai un avvio normale, che erediterebbe i diritti). La domanda viene ripulita dai caratteri che il terminale interpreterebbe (`;`, `&`, virgolette…). Senza Windows Terminal si usa il Prompt dei comandi.
3. **Debloat della NVIDIA App con Claude Code.** La NVIDIA App **resta installata**: Francesco la usa. MegaDebloater avvia Claude Code collegato alla NVIDIA App, e Claude Code la ripulisce dalle funzioni che l'utente non usa.

   **Collegamento.**
   - Dalla versione 11.0.9 (ottobre 2026) la NVIDIA App ha un server MCP locale su `http://127.0.0.1:13508/mcp`.
   - Si attiva con NVIDIA App → Impostazioni → Funzionalità → "Consenti agli agenti IA di controllare NVIDIA App" (nome da verificare nella versione italiana).
   - In alternativa c'è il ponte stdio `C:\Program Files\NVIDIA Corporation\NVIDIA App\McpServer\NvAppMcpServer.exe`.

   **Il flusso** (pulsante "Ripulisci la NVIDIA App con Claude", visibile solo se c'è la NVIDIA App):
   1. MegaDebloater controlla che Claude Code sia installato e che il server risponda: qualcosa in ascolto su `127.0.0.1:13508` (`GetExtendedTcpTable`). Verificato sul PC di sviluppo: la porta risulta del processo System (PID 4), perché il server usa il servizio HTTP di Windows (http.sys), quindi il proprietario non si controlla. Se il server è spento, spiega dove attivarlo e offre «Controlla di nuovo». La scheda sta in Debloat › Gaming e input e compare solo se c'è `NvAppMcpServer.exe`.
   2. Prepara la cartella di lavoro `MegaDebloater_data\claude\nvidia\` con:
      - `.mcp.json` per Claude Code:
        ```json
        { "mcpServers": { "nvidia-app": { "type": "http", "url": "http://127.0.0.1:13508/mcp" } } }
        ```
      - un `CLAUDE.md` con obiettivo, elenco delle funzioni da valutare, regole e formato del registro delle modifiche;
      - il rapporto `--report` della sezione hardware e driver.
   3. Apre Windows Terminal in quella cartella con `claude "Ripulisci la NVIDIA App seguendo CLAUDE.md"`.
      - Claude Code gira nella **modalità permessi normale**: chiede conferma per ogni strumento MCP e per ogni comando.
      - Non usare mai la modalità che salta i permessi.

   **Cosa dice `CLAUDE.md` a Claude Code.**
   - Prima chiedere all'utente quali funzioni usa (registrazione, Instant Replay, filtri, overlay statistiche, ottimizzazione giochi, DLSS override, RTX HDR, G-Assist, laptop). Poi proporre un piano e applicarlo solo dopo il suo sì.
   - **Strumenti MCP disponibili**: 12, di cui 6 in sola lettura e 6 che modificano. Le azioni utili al debloat sono poche:
     - Instant Replay e highlights spenti (`nvapp_overlay_capture`);
     - filtri e Dynamic Vibrance spenti (`nvapp_overlay_configure_filters`);
     - overlay delle statistiche nascosto (`nvapp_overlay_configure_stats`);
     - lettura di stato, driver e giochi installati.
     
     Gli strumenti dell'overlay rispondono `overlay_not_available` se l'overlay è spento.
   - **Il resto non è esposto dal server MCP**: condivisione dati, overlay generale, filtri di gioco e modalità foto, funzioni beta, G-Assist, avvio con Windows, notifiche. Claude Code lo fa con i suoi strumenti:
     - cerca dove la versione installata salva quelle impostazioni (`%LOCALAPPDATA%\NVIDIA Corporation`, `%PROGRAMDATA%\NVIDIA Corporation`, `HKCU`/`HKLM\SOFTWARE\NVIDIA Corporation`);
     - le modifica solo se il formato è chiaro e con la NVIDIA App chiusa;
     - altrimenti dice all'utente esattamente dove cliccare.
   - **Mai toccati**: il driver, il Pannello di controllo NVIDIA, il servizio `NVIDIA Display Container LS`, PhysX, l'audio HDMI/DP.
   - **Registro delle modifiche**: scrivere ogni modifica, con valore prima → dopo, in `changes.json` nella cartella di lavoro (per annullarle si richiama Claude con lo stesso file).
   - **Alla fine**: chiedere all'utente se spegnere di nuovo il server per agenti. Finché è acceso, qualsiasi programma in esecuzione sul PC può collegarsi; l'interruttore si spegne solo dall'interfaccia della NVIDIA App.

   **Dopo gli aggiornamenti.** Gli aggiornamenti dei driver e della NVIDIA App possono riattivare queste funzioni. "Confronta col riferimento" (5.6) segnala le differenze che riesce a leggere; poi basta rilanciare il flusso.

4. **Attivazione e BitLocker** sempre visibili in Sicurezza, con spiegazione dei codici d'errore comuni.

Escluse su richiesta di Francesco:

- promemoria e manutenzione pianificata;
- temperature;
- versione semplice e puntine;
- tema chiaro;
- programmi consigliati da installare;
- modalità "solo prova";
- rapporto HTML o rapporto da mandare ad altri (sostituiti dall'integrazione con Claude Code);
- cartella dati di riserva in `%LOCALAPPDATA%`;
- modalità esperto o funzioni nascoste: chi usa l'app è considerato un utente esperto.

---

## 7. Regole di sicurezza per l'agente

1. **Mai** cancellare, disinstallare o modificare senza anteprima e conferma esplicita.
2. **Mai** disattivare Windows Update, Defender o il firewall, rimuovere servizi di sistema o modificare file in `C:\Windows\System32`. Uniche eccezioni: le voci del livello Avanzato (5.7), con conferma doppia, punto di ripristino verificato e annullamento.
3. Ogni tweak ha uno **snapshot** (il file di ripristino, scritto prima di cambiare) e un **annullamento** testato.
4. **Punto di ripristino verificato** prima dei gruppi di modifiche al sistema (5.9).
5. Le cancellazioni saltano i file in uso e non seguono junction e collegamenti simbolici.
6. Nessuna rete in background, nessuna telemetria, nessun download ed esecuzione di script remoti.
7. **Niente Windows Sandbox** (scelta di Francesco). Le funzioni che modificano il sistema si provano sul PC reale, così:
   - prima con i test automatici sul registro finto;
   - poi una voce alla volta, con punto di ripristino verificato;
   - per ogni voce, verificare che l'interruttore spento e il file di ripristino riportino lo stato di prima;
   - le voci Avanzate per ultime.
8. La modalità `--report` è **solo lettura**: non deve mai modificare nulla.
9. Log leggibile di ogni operazione in `MegaDebloater_data\logs`.
10. Nessun valore specifico del PC di Francesco scritto nel codice (principio 6).

---

## 8. Ambiente di sviluppo

- **Dove**: su Windows, sul PC di Francesco, con **Claude Code installato direttamente su Windows**, in una cartella di progetto con Git. L'app si compila, si esegue e si prova lì.
- **Editor: VSCodium**, niente IDE Visual Studio. Estensioni da Open VSX:
  - **clangd**: completamento e diagnostica da `compile_commands.json`;
  - **CMake Tools**: rileva il kit MSVC.
  
  L'estensione C/C++ di Microsoft non è utilizzabile su VSCodium.
- **Toolchain: MSVC** dai **Build Tools for Visual Studio 2026**:
  - carico di lavoro "Strumenti di compilazione C++" con i componenti consigliati: MSVC x64, Windows 11 SDK, strumenti CMake con CMake e Ninja;
  - si compila dal **Developer PowerShell for VS**, oppure da VSCodium con il kit MSVC di CMake Tools.
- **Librerie Windows da collegare**: `wevtapi`, `wbemuuid`, `winhttp`, `ws2_32`, `crypt32`, `powrprof`, `srclient`, `d3d11`, `dxgi`, `windowsapp`.
- **Build**:
  - comandi: `cmake --preset release` e `cmake --build --preset release` (preset `debug` per lo sviluppo);
  - flag: `/O2 /MT /permissive- /utf-8 /std:c++20`, `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`, `CMAKE_EXPORT_COMPILE_COMMANDS=ON`;
  - sottosistema Windows;
  - manifest incorporato: DPI per-monitor v2, Common Controls v6, `asInvoker`;
  - icona.
- **Git** per il versionamento. Niente Windows Sandbox né macchine virtuali.
- **Immagini dell'interfaccia per l'agente** (aggiunto in M0): `MegaDebloater.exe --screenshot <cartella> [--scale 100,150,200] [--size 1280x840]` disegna ogni pagina fuori schermo e salva un PNG per pagina e per scala, senza finestre né UAC, in sola lettura. Così Claude Code controlla la grafica da solo. Per catturare la finestra vera (che gira da amministratore e va in primo piano) c'è `tools\screenshot.ps1`.
- **Risultato**: `MegaDebloater.exe` singolo, di pochi MB.

---

## 9. Tappe di sviluppo e criteri di accettazione

| Tappa | Contenuto | Fatto quando |
|---|---|---|
| **M0 Base** | Progetto CMake + Ninja con MSVC, finestra Win32 + DX11 + ImGui, font con riserva, tema scuro, DPI, barra laterale con le sezioni vuote, rilancio elevato all'avvio, cartella dati accanto all'exe (errore chiaro se non scrivibile), log, versione | Un solo exe che si avvia all'istante con un solo UAC, è nitido su ogni DPI e a riposo non usa CPU |
| **M1 Lettura + rapporto** | Panoramica con dischi, Salute (errori raggruppati, dischi, sicurezza, attivazione, BitLocker), controllo capillare di Sistema in sola lettura, riferimento (salva e confronta), `--report` in md e json | Sul PC di Francesco i dati sono corretti (7800X3D, RTX 5060 Ti PCIe 5.0 x8, 32 GB a 6400 in dual channel, Netac NVMe PCIe 4.0 x4, LAN 2.5 Gbps, 160 Hz in DisplayPort, Kernel-Power 41 e disk 51 USB innocui). Salvato il riferimento, il confronto dice "Tutto come previsto". Claude Code lancia `--report` e legge il risultato senza UAC. |
| **M2 Pulizia** | Categorie della 5.2 compresi browser rilevati e cache conda/pip/npm, calcolo dimensioni, anteprima, esecuzione, riepilogo, Cestino a parte | Libera spazio senza errori, salta i file in uso, i numeri prima e dopo tornano |
| **M3 Posta** | Collegamento IMAP con password per le app, modulo Gmail multi-casella della 5.8 | Seguendo solo i passi dell'app si collega una casella in pochi minuti. Due caselle collegate; analisi di 1 anno, one-click, Cestino e Blocca funzionano; un codice revocato viene segnalato e si sostituisce dalla pagina |
| **M4 Configura** | Motore tweak con interruttori e file di ripristino, punto di ripristino verificato (5.9), voci applicabili di Sistema, sezione Debloat a schede (programmi all'avvio, catalogo con pallini d'impatto, Zona pericolosa con il livello Avanzato) | Ogni voce e ogni programma all'avvio si accende e si spegne; il file di ripristino riporta esattamente lo stato precedente (test con registro finto + prova sul PC reale, una voce alla volta, con punto di ripristino verificato) |
| **M5 Programmi** | Installati con disinstallazione, Aggiornamenti via winget, rimozione app del catalogo e reinstallazione | Disinstalla, aggiorna; un'app tolta si reinstalla |
| **M6 Rifinitura** | Spazio, Impostazioni, pulsante "Chiedi a Claude", flusso "Ripulisci la NVIDIA App con Claude" (6.3), README d'uso | "Chiedi a Claude" apre Claude Code con la domanda giusta; senza Claude Code rimanda alla pagina di installazione |
| **Monitor** (dicembre 2026) | Sezione Monitor della 5.11: processi raggruppati e classificati, cosa li fa ripartire, passi a mano, «Cosa mi sta bloatando» con storico, analisi di Claude in background | Sul PC di Francesco l'elenco è corretto (essenziali protetti, app di sistema separate, servizi di terzi riconosciuti), i passi aprono il punto giusto di Windows, l'analisi di Claude torna nella pagina |
| **M7 Chiusura** | Rifinitura grafica fedele agli screenshot, prova completa su almeno un altro PC (meglio un portatile) | L'app copre tutto il piano e funziona su un PC diverso da quello di Francesco |

Ogni tappa si chiude con:

- build pulita;
- test verdi;
- breve nota per Francesco su cosa provare e come;
- commit Git.

---

## 10. Come avviare l'agente

1. Sul PC Windows installa gli strumenti di sviluppo (lista a parte), crea una cartella vuota (es. `C:\Progetti\MegaDebloater`) e copiaci questo file come `docs/PIANO.md`.
2. Avvia Claude Code in quella cartella e dagli questo messaggio:

> Leggi `docs/PIANO.md`. È il piano completo di un'app Windows che voglio costruire con te. Prima di scrivere codice, riassumimi in poche righe cosa hai capito, elencami i dubbi aperti e proponimi eventuali correzioni al piano. Poi realizza solo la tappa **M0**, fermati e dimmi come provarla. Lavora una tappa alla volta, aspettando il mio via prima di passare alla successiva, e rispetta sempre le regole di sicurezza della sezione 7.

3. Rivedi ogni tappa sul PC reale prima di dare il via alla successiva.

### Ordine di lavoro sul PC

- Gli strumenti di sviluppo si installano **sul PC già pulito da Rufus, prima del debloat**.
- **Tutto ciò che passa da winget o dallo Store va installato prima di togliere il Microsoft Store.**
- MegaDebloater tocca solo le voci del suo catalogo e cache e file temporanei, **mai** i programmi installati dall'utente. Git, VSCodium, Build Tools e Claude Code compaiono in Programmi come normali programmi.
- La cartella del progetto è esclusa dalla Pulizia.

### Decisioni ancora aperte

- ~~**Windows 10**~~ — **Deciso**: Windows 10 non interessa, l'app è solo per Windows 11. Nessun lavoro né prova dedicati a Windows 10.
