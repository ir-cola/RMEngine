; RMEngine のインストーラー (Inno Setup 6.7。tools\make_installer.ps1 が作る。docs\PLUGIN_DISTRIBUTION.md 8-d)
;
; 本体は中に入れない。実行したときに BaseUrl から次の 2 つを落とす:
;   latest.ini         [RMEngine] Version / File / Sha256
;   RMEngine-<版>.7z   本体 (Sha256 が合わなければ入れない)
; だから新しい版を出すとき、このインストーラーは作り直さなくてよい。
#ifndef BaseUrl
  #error BaseUrl がありません (tools\make_installer.ps1 から作る)
#endif
#ifndef OutDir
  #error OutDir がありません
#endif

[Setup]
; AppId は変えない (変えると、前の版と別の物として入る)
AppId={{7E0B6E2C-5B1D-4C7A-9B53-2F7C6D1A84E9}
AppName=RMEngine
AppVersion=1.0
AppVerName=RMEngine
AppPublisher=IRGames
AppCopyright=Copyright (C) 2026 IRGames
VersionInfoVersion=1.0.0.0
VersionInfoProductName=RMEngine
VersionInfoDescription=RMEngine Setup
; 自分のユーザーだけに入れる (管理者の許可は要らない): %LOCALAPPDATA%\Programs\RMEngine
PrivilegesRequired=lowest
DefaultDirName={autopf}\RMEngine
DisableProgramGroupPage=yes
DisableDirPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ArchiveExtraction=enhanced/nopassword
WizardStyle=modern
SetupIconFile=..\resources\app.ico
UninstallDisplayIcon={app}\RM_Engine.exe
UninstallDisplayName=RMEngine
OutputDir={#OutDir}
OutputBaseFilename=RMEngine-Setup

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"

[CustomMessages]
en.DownloadTitle=Downloading RMEngine
ja.DownloadTitle=RMEngine をダウンロードしています
en.DownloadDesc=Getting the latest version from the internet.
ja.DownloadDesc=インターネットから最新の版を落としています。
en.DownloadFailed=RMEngine could not be downloaded. Check your internet connection and try again.
ja.DownloadFailed=RMEngine をダウンロードできませんでした。インターネットの接続を確かめて、もう一度試してください。
en.BadManifest=The download information could not be read. Please try again later.
ja.BadManifest=ダウンロードの情報を読めませんでした。時間をおいて、もう一度試してください。
en.Running=RMEngine is running. Close it and try again.
ja.Running=RMEngine が動いています。閉じてから、もう一度試してください。

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[InstallDelete]
; 新しい版で無くなったヘルプや翻訳を残さない (前の版が入っているときだけ)
Type: filesandordirs; Name: "{app}\Help"; Check: HasOldVersion
Type: filesandordirs; Name: "{app}\Lang"; Check: HasOldVersion

[Files]
Source: "{tmp}\payload.7z"; DestDir: "{app}"; Flags: external extractarchive recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{autoprograms}\RMEngine"; Filename: "{app}\RM_Engine.exe"
Name: "{autodesktop}\RMEngine"; Filename: "{app}\RM_Engine.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\RM_Engine.exe"; Description: "{cm:LaunchProgram,RMEngine}"; Flags: nowait postinstall skipifsilent

[Code]
const
  Base = '{#BaseUrl}';
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{7E0B6E2C-5B1D-4C7A-9B53-2F7C6D1A84E9}_is1';

var
  Page: TDownloadWizardPage;
  Version: String;

procedure InitializeWizard;
begin
  Page := CreateDownloadPage(CustomMessage('DownloadTitle'), CustomMessage('DownloadDesc'), nil);
  Page.ShowBaseNameInsteadOfUrl := True;
end;

function HasOldVersion: Boolean;
begin
  Result := FileExists(ExpandConstant('{app}\RM_Engine.files.json')) and FileExists(ExpandConstant('{app}\RM_Engine.exe'));
end;

{ 動いている exe は書き込みで開けない }
function IsRunning: Boolean;
var
  Name: String;
  F: TFileStream;
begin
  Result := False;
  Name := ExpandConstant('{app}\RM_Engine.exe');
  if not FileExists(Name) then Exit;
  try
    F := TFileStream.Create(Name, fmOpenReadWrite);
    F.Free;
  except
    Result := True;
  end;
end;

{ 落とす名前は英数字と . _ - だけ (ほかの場所を指させない) }
function SafeName(const S: String): Boolean;
var
  I: Integer;
begin
  Result := (Length(S) > 0) and (Length(S) <= 100) and (Pos('..', S) = 0);
  for I := 1 to Length(S) do
    if Pos(Lowercase(S[I]), 'abcdefghijklmnopqrstuvwxyz0123456789._-') = 0 then Result := False;
end;

function Fetch(const Url, Name, Sha256: String): Boolean;
begin
  Page.Clear;
  Page.Add(Url, Name, Sha256);
  try
    Page.Download;
    Result := True;
  except
    Log('Download failed: ' + Url + ': ' + GetExceptionMessage);
    Result := False;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Ini, FileName, Hash: String;
begin
  Result := '';
  if IsRunning then begin
    Result := CustomMessage('Running');
    Exit;
  end;
  Page.Show;
  try
    if not Fetch(Base + 'latest.ini', 'latest.ini', '') then begin
      Result := CustomMessage('DownloadFailed');
      Exit;
    end;
    Ini := ExpandConstant('{tmp}\latest.ini');
    Version := GetIniString('RMEngine', 'Version', '', Ini);
    FileName := GetIniString('RMEngine', 'File', '', Ini);
    Hash := GetIniString('RMEngine', 'Sha256', '', Ini);
    { ハッシュが空だと確かめずに入ってしまうので、長さも見る }
    if (not SafeName(Version)) or (not SafeName(FileName)) or (Length(Hash) <> 64) then begin
      Result := CustomMessage('BadManifest');
      Exit;
    end;
    if not Fetch(Base + FileName, 'payload.7z', Hash) then
      Result := CustomMessage('DownloadFailed');
  finally
    Page.Hide;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  { 「インストールされているアプリ」に、落とした本体の版を出す }
  if CurStep = ssPostInstall then
    RegWriteStringValue(HKCU, UninstallKey, 'DisplayVersion', Version);
end;

function InitializeUninstall: Boolean;
begin
  Result := not IsRunning;
  if not Result then
    SuppressibleMsgBox(CustomMessage('Running'), mbError, MB_OK, IDOK);
end;
