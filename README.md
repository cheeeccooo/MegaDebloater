# MegaDebloater

Tiene Windows 11 pulito, senza bloat e configurato bene. Un solo file, `MegaDebloater.exe`, con tutti i dati in una cartella accanto.

Niente viene cancellato, disinstallato o cambiato senza un'anteprima e la tua conferma. Ogni modifica si può annullare.

## Installare

`MegaDebloater-Setup.exe` chiede dove mettere il programma e quali icone creare. Riaperto, aggiorna, ripara o disinstalla. Disinstallando chiede se cancellare anche i dati: se rispondi no, restano.

Il Setup non è obbligatorio: il programma è un solo file e funziona anche copiato in una cartella qualsiasi, o su una chiavetta.

## Avvio

- Doppio clic su `MegaDebloater.exe`, o sulla sua icona. Windows chiede i diritti di amministratore: servono per leggere e configurare il sistema.
- I dati stanno in `MegaDebloater_data`, accanto all'exe: log, file di ripristino, impostazioni, caselle di posta (codici cifrati), rapporti per Claude. L'app non scrive altrove e non si avvia da sola.
- Se copi l'exe a mano, mettilo in una cartella dove si può scrivere (non in `Program Files`). Per portare i dati su un'altra copia, sposta la cartella `MegaDebloater_data` accanto a quella.
- Funziona solo su Windows 11, a 64 bit.

## Le sezioni

| Sezione | A cosa serve |
|---|---|
| **Panoramica** | Il PC in breve: hardware, dischi con cosa occupa lo spazio, una riga per ogni sezione. |
| **Pulizia** | File temporanei, cache, resti di Windows Update e dei browser. Mostra quanto si libera; le voci «Da rivedere» non sono scelte all'inizio. Il Cestino si svuota a parte. |
| **Spazio** | Le cartelle più grandi di ogni disco, una dentro l'altra. Clic per aprire una cartella in Esplora file. Da qui non si cancella niente. |
| **Programmi** | Programmi e app dello Store installati, con ricerca e ordinamento. **Disinstalla** toglie tutto: il programma per tutti gli utenti e, dopo una seconda conferma, i residui (cartelle e chiavi del registro). **Aggiornamenti** usa winget, solo quando premi «Cerca aggiornamenti». |
| **Salute** | Errori degli ultimi 30 giorni raggruppati per causa, con cosa significano e cosa fare; dischi; sicurezza, attivazione e BitLocker. |
| **Posta** | Caselle Gmail collegate con una password per le app: mittenti raggruppati, disiscrizione con un clic, cestino, blocco. Legge solo le intestazioni, mai il testo delle mail. |
| **Sistema** | Controllo capillare del PC (energia, memoria, BIOS, schermo, driver, aggiornamenti) con le correzioni proposte. «Salva come riferimento» e «Confronta» dicono cosa è cambiato dopo un aggiornamento. |
| **Debloat** | Le impostazioni di Windows a interruttori, a schede per argomento: avvio, Start, app preinstallate, Esplora file, privacy, IA, giochi, sistema. Ogni voce ha la sua spiegazione e il link all'interruttore di Windows corrispondente. |
| **Monitor** | Cosa gira sul PC, raggruppato e classificato (essenziale, di Windows, facoltativo, da fermare, da valutare), con CPU, memoria, disco e cosa lo fa ripartire. Per ogni voce i passi per fermarla **a mano** e il pulsante che apre il punto giusto di Windows: da qui l'app non ferma niente. «Cosa mi sta bloatando» mette in classifica cosa pesa di più da quando è acceso il PC e nelle ultime 24 ore o 7 giorni (storico registrato mentre l'app è aperta). «Analizza con Claude» fa leggere l'elenco a Claude Code in background (consuma parte del tuo limite d'uso di Claude) e mostra i suoi consigli nelle righe. |
| **Impostazioni** | Percorsi esclusi dalla pulizia, categorie scelte all'inizio, caselle di posta, cartella dati. |

## Debloat: come funziona

- **Interruttore acceso = modifica attiva** (o app tolta). Spento = il valore di Windows.
- Le voci scrivono la stessa chiave dell'interruttore di Impostazioni (più il criterio, dove serve): app e Windows restano allineati. «In parte» vuol dire che solo una parte dei valori è a posto.
- Se qualcosa cambia fuori dall'app (da Impostazioni, da un altro programma), l'app se ne accorge e blocca le modifiche finché non premi **Ricarica**.
- Le **app preinstallate** si tolgono per tutti gli utenti e anche per gli account nuovi. Spegnendo l'interruttore si apre la pagina dell'app nel Microsoft Store (mai winget con la sorgente `msstore`).
- La **zona pericolosa** di ogni scheda ha le voci con un effetto concreto ma un rischio (ibernazione, spazio riservato, DiagTrack, driver da Windows Update, versione di Windows, Microsoft Store…): mai preselezionate, con una seconda conferma e un punto di ripristino verificato.

## Riferimento delle impostazioni

In cima a Debloat, **«Salva come riferimento»** fotografa le impostazioni di adesso: ogni voce del catalogo con i suoi valori e i programmi all'avvio. Da quel momento l'app confronta da sola lo stato del PC con il riferimento e, dopo un aggiornamento di Windows, elenca cosa è cambiato (voci non più attive, valori cambiati, programmi tornati all'avvio). **«Rimetti come nel riferimento»** sceglie gli interruttori giusti; poi «Applica», con la solita anteprima. Il file è `MegaDebloater_data\riferimento-impostazioni.json`.

## Annullare

- **Interruttore**: spegnilo e applica. Rimette il valore di prima o quello di Windows.
- **File di ripristino**: prima di ogni modifica l'app scrive i valori di adesso in `MegaDebloater_data\ripristino\<data ora> <titolo>.reg`. Doppio clic sul file e «Sì»: tornano com'erano, anche senza l'app. Quello che un `.reg` non sa fare (ibernazione, piano energetico, app…) è scritto nel file come comando da lanciare.
- **Punto di ripristino**: prima di ogni gruppo di modifiche al sistema e di ogni disinstallazione l'app ne crea uno e controlla che Windows lo elenchi. Se la Protezione sistema è spenta lo dice e propone di accenderla (pagina Sistema).
- I file cancellati dalla Pulizia e dai residui non si recuperano: la conferma lo dice.
- Tutto finisce nel log, in `MegaDebloater_data\logs`.

## Chiedi a Claude

Panoramica, Salute (anche per ogni gruppo di errori) e Sistema hanno il pulsante **Chiedi a Claude**:

- l'app scrive il rapporto del PC in `MegaDebloater_data\claude\report.md`, con un `CLAUDE.md` che spiega cos'è e la regola «non applicare modifiche al sistema senza chiedere»;
- apre Windows Terminal in quella cartella con Claude Code e la domanda della pagina. Claude Code gira con i tuoi diritti normali, non come amministratore;
- se Claude Code non è installato, il pulsante lo dice e apre la pagina ufficiale di installazione.

In **Debloat › Gaming e input**, se c'è la NVIDIA App, **Ripulisci la NVIDIA App con Claude** collega Claude Code al server per agenti IA della NVIDIA App (da accendere nell'app: Impostazioni › Funzionalità). Claude chiede quali funzioni usi, propone un piano e spegne solo il resto, dopo il tuo sì; ogni modifica finisce in `MegaDebloater_data\claude\nvidia\changes.json`. Driver, Pannello di controllo NVIDIA, PhysX e audio HDMI non si toccano.

## Riga di comando

```
MegaDebloater.exe --report [--section <nome>] [--format md|json] [--out <file>]
```

Rapporto **in sola lettura**: niente finestre, niente richiesta di amministratore, niente modifiche. Sezioni: `hardware`, `salute`, `sistema`, `catalogo`, `avvio`, `programmi`, `spazio`, `pulizia`, `riferimento`, `monitor`. Senza amministratore alcuni dati sono marcati «non letto: serve amministratore».

`MegaDebloater.exe --help` mostra tutte le opzioni.

## Compilare

Servono i Build Tools for Visual Studio (MSVC x64, CMake, Ninja) e, solo per il Setup, Inno Setup 6. Da qualsiasi terminale:

```
build.cmd [release|debug]          compila (senza dire quale: release)
build.cmd [release|debug] prove    compila e lancia le prove
build.cmd [release|debug] avvia    compila e apre il programma
build.cmd setup                    crea build\MegaDebloater-Setup.exe
```

Il programma finisce in `build\Release` o `build\Debug`, le cartelle di lavoro di CMake in `build\cmake`. Attenzione: aprendolo da lì, i dati nascono in `build\Release\MegaDebloater_data`; non cancellare `build` senza averli spostati.

A ogni push GitHub compila, prova e crea il Setup; un tag `vX.Y.Z`, uguale alla versione in `CMakeLists.txt`, lo pubblica nelle Release. Il piano completo del progetto è in [docs/PIANO.md](docs/PIANO.md).
