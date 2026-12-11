#define MyAppName "LiteProcManager"
#define MyAppPublisher "LiteProcManager"
#define MyAppExeName "LiteProcManager.exe"
; VersionFile and AppBinDir can be overridden on the ISCC command line
; (/DVersionFile=... /DAppBinDir=...) so that the check below can be tested
; in isolation.
#ifndef VersionFile
  #define VersionFile SourcePath + "..\VERSION"
#endif
#ifndef AppBinDir
  #define AppBinDir SourcePath + "..\bin\Release"
#endif
#define MyAppVersion Trim(FileRead(FileOpen(VersionFile)))

; Refuse to package an executable whose file version differs from VERSION, so
; that running ISCC alone after a version bump cannot ship a stale build.
#define MyExeFileVersion GetVersionNumbersString(AppBinDir + "\" + MyAppExeName)
#if MyExeFileVersion != MyAppVersion + ".0"
  #error LiteProcManager.exe file version does not match VERSION. Rebuild the application before creating the installer.
#endif

[Setup]
AppId={{B3B9B2F0-3E7E-4C2B-9B0E-6C7B7A6E9C11}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
VersionInfoVersion={#MyAppVersion}.0
AppPublisher={#MyAppPublisher}
DefaultDirName={userappdata}\Programs\{#MyAppName}
DisableDirPage=yes
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
DisableWelcomePage=no
UninstallDisplayName={#MyAppName} ({username}@{code:GetUserDomain})
UninstallDisplayIcon={app}\{#MyAppExeName}
OutputBaseFilename=LiteProcManagerSetup
OutputDir=..\dist
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
WizardImageFile=images\wizard_large.bmp
WizardSmallImageFile=images\wizard_small.bmp
SetupIconFile=images\app.ico
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=
ArchitecturesAllowed=x64compatible
;ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#AppBinDir}\LiteProcManager.exe"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "{#MyAppName}"; Flags: uninsdeletevalue dontcreatekey
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "{#MyAppExeName}"; Flags: uninsdeletevalue dontcreatekey

[Code]
function GetUserDomain(Param: string): string;
begin
  Result := GetEnv('USERDOMAIN');
  if Result = '' then
    Result := 'unknown';
end;
