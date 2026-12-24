; Il Setup di MegaDebloater: lo crea «build.cmd setup» (Inno Setup 6) in build\MegaDebloater-Setup.exe, con il programma
; già compilato. La prima volta installa; se MegaDebloater c'è già propone di aggiornarlo, ripararlo o disinstallarlo.
; I dati (MegaDebloater_data) stanno accanto al programma, nella cartella scelta: il Setup non li tocca, e disinstallando
; chiede se toglierli. Senza finestre: /VERYSILENT.
#ifndef Version
  #error Si lancia con build.cmd setup
#endif
#define Id "{3E5D2C74-91A6-4F0B-A7C8-52B9E0D6147F}"

[Setup]
AppId={{#Id}
AppName=MegaDebloater
AppVersion={#Version}
AppVerName=MegaDebloater {#Version}
AppPublisher=MegaDebloater
VersionInfoVersion={#Version}
; nell'utente, senza diritti di amministratore: MegaDebloater li chiede quando si apre
PrivilegesRequired=lowest
DefaultDirName={autopf}\MegaDebloater
DisableDirPage=auto
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 11
MinVersion=10.0.22000
; il nome che MegaDebloater tiene finché è aperto (main.cpp): così non si aggiorna e non si disinstalla mentre lavora
AppMutex=MegaDebloater-aperto
WizardStyle=modern
SetupIconFile=res\app.ico
Compression=lzma2/max
SolidCompression=yes
SourceDir=..
OutputDir=build
OutputBaseFilename=MegaDebloater-Setup
UninstallDisplayName=MegaDebloater
UninstallDisplayIcon={app}\MegaDebloater.exe

[Languages]
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

[Messages]
WizardSelectTasks=Icone
SelectTasksDesc=Dove vuoi trovare MegaDebloater?
SelectTasksLabel2=Scegli dove mettere un'icona, poi seleziona "Avanti". Se le togli tutte e due, MegaDebloater si apre dalla sua cartella.
FinishedLabel=MegaDebloater è installato.%n%nQuando si apre, Windows chiede i diritti di amministratore: servono per leggere e configurare il sistema.
FinishedLabelNoIcons=MegaDebloater è installato.%n%nQuando si apre, Windows chiede i diritti di amministratore: servono per leggere e configurare il sistema.

[Tasks]
Name: "desktop"; Description: "Aggiungi un'icona sul &desktop"
Name: "start"; Description: "Aggiungi al menu &Start"; Flags: unchecked

[InstallDelete]
; una scelta tolta aggiornando toglie anche il collegamento di prima
Type: files; Name: "{autodesktop}\MegaDebloater.lnk"; Tasks: not desktop
Type: files; Name: "{autoprograms}\MegaDebloater.lnk"; Tasks: not start

[Files]
Source: "build\Release\MegaDebloater.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autodesktop}\MegaDebloater"; Filename: "{app}\MegaDebloater.exe"; Tasks: desktop
Name: "{autoprograms}\MegaDebloater"; Filename: "{app}\MegaDebloater.exe"; Tasks: start

[Run]
Filename: "{app}\MegaDebloater.exe"; Description: "Apri MegaDebloater"; Flags: nowait postinstall skipifsilent

[Code]
const
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#Id}_is1';

var
  ChoicePage: TInputOptionWizardPage;
  TimeLabel: TNewStaticText;
  Leaving: Boolean;
  Began: DWORD;

function GetTickCount: DWORD; external 'GetTickCount@kernel32.dll stdcall';

{ ---- quanto manca ---- }
function InWords(Seconds: Integer): String;
begin
  if Seconds < 5 then Result := 'mancano pochi secondi'
  else if Seconds < 60 then Result := Format('mancano circa %d secondi', [((Seconds + 4) div 5) * 5])
  else if Seconds < 90 then Result := 'manca circa 1 minuto'
  else Result := Format('mancano circa %d minuti', [(Seconds + 30) div 60]);
end;

procedure CurInstallProgressChanged(CurProgress, MaxProgress: Integer);
var
  Part: Extended;
  Spent: DWORD;
  Text: String;
begin
  if MaxProgress <= 0 then Exit;
  if Began = 0 then Began := GetTickCount;
  Part := 1.0 * CurProgress / MaxProgress;
  Text := IntToStr(Round(100 * Part)) + '%';
  Spent := GetTickCount - Began;
  if (Spent > 1000) and (Part > 0.05) and (Part < 1) then      { prima la stima non dice niente }
    Text := Text + ', ' + InWords(Round(Spent / 1000 * (1 - Part) / Part));
  TimeLabel.Caption := Text;
end;

{ ---- la finestra ---- }
procedure InitializeWizard;
var
  Before, First: String;
  Old, New: Int64;
begin
  if RegQueryStringValue(HKA, UninstallKey, 'DisplayVersion', Before) then begin
    First := 'Aggiorna alla versione {#Version}';
    if StrToVersion(Before, Old) and StrToVersion('{#Version}', New) then begin
      if ComparePackedVersion(Old, New) = 0 then First := 'Ripara: rimette il programma com''era';
      if ComparePackedVersion(Old, New) > 0 then First := 'Torna alla versione {#Version}, più vecchia di quella installata';
    end;
    ChoicePage := CreateInputOptionPage(wpWelcome, 'MegaDebloater è già installato', 'C''è la versione ' + Before + '. Che cosa vuoi fare?',
      'Impostazioni, caselle di posta e file di ripristino restano dove sono.', True, False);
    ChoicePage.Add(First);
    ChoicePage.Add('Disinstalla MegaDebloater');
    ChoicePage.Values[0] := True;
  end;
  TimeLabel := TNewStaticText.Create(WizardForm);
  TimeLabel.Parent := WizardForm.InstallingPage;
  TimeLabel.Top := WizardForm.ProgressGauge.Top + WizardForm.ProgressGauge.Height + ScaleY(8);
end;

function Writable(Dir: String): Boolean;
var
  Existing, Probe: String;
begin
  Existing := Dir;
  while not DirExists(Existing) and (ExtractFileDir(Existing) <> Existing) do Existing := ExtractFileDir(Existing);
  Probe := GenerateUniqueName(Existing, '.tmp');
  Result := CreateDir(Probe) and RemoveDir(Probe);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Command: String;
  Code: Integer;
begin
  Result := True;
  if WizardSilent then Exit;
  if (ChoicePage <> nil) and (CurPageID = ChoicePage.ID) and ChoicePage.Values[1] then begin
    Result := False;
    if RegQueryStringValue(HKA, UninstallKey, 'UninstallString', Command)
        and Exec(RemoveQuotes(Command), '', '', SW_SHOW, ewNoWait, Code) then begin
      Leaving := True;
      WizardForm.Close;
    end else
      MsgBox('Non riesco ad aprire la disinstallazione: prova da Impostazioni, App installate.', mbError, MB_OK);
  end else if (CurPageID = wpSelectDir) and not Writable(WizardDirValue) then begin
    Result := False;
    MsgBox('In questa cartella non posso scrivere, e MegaDebloater ci tiene i suoi dati. Scegline un''altra.', mbError, MB_OK);
  end;
end;

procedure CancelButtonClick(CurPageID: Integer; var Cancel, Confirm: Boolean);
begin
  if Leaving then Confirm := False;
end;

{ ---- la disinstallazione: i dati solo se lo si chiede ---- }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Data: String;
begin
  Data := ExpandConstant('{app}\MegaDebloater_data');
  if (CurUninstallStep = usUninstall) and not UninstallSilent and DirExists(Data) then
    if MsgBox('Cancello anche i dati di MegaDebloater?' + #13#10#13#10 +
        'Sono le impostazioni, le caselle di posta collegate, i log e i file di ripristino, che servono per annullare le modifiche ' +
        'fatte a Windows. Non si recuperano.' + #13#10#13#10 + 'Con «No» restano in:' + #13#10 + Data,
        mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      DelTree(Data, True, True, True);
end;
