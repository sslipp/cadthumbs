; Inno Setup 6 script. Build it with scripts\package.ps1, which stages the
; files and passes SourceDir / AppVersion / OutputDir on the command line.

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\CadThumbs"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
AppId={{2F5E812E-A12B-494E-B34B-CACBA69D2B7C}
AppName=CadThumbs
AppVersion={#AppVersion}
AppVerName=CadThumbs {#AppVersion}
AppPublisher=CadThumbs
AppPublisherURL=https://github.com/sslipp/cadthumbs
AppSupportURL=https://github.com/sslipp/cadthumbs/issues
AppUpdatesURL=https://github.com/sslipp/cadthumbs/releases
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\CadThumbs
DisableProgramGroupPage=yes
DisableReadyPage=yes
; Installs for the current user without asking for administrator rights; the
; first page lets you switch to "all users" if you want that instead.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesAssociations=yes
; The DLL may be sitting in one of Explorer's thumbnail host processes.
CloseApplications=yes
RestartApplications=no
SetupIconFile=..\src\app\cadthumbs.ico
UninstallDisplayIcon={app}\CadThumbs.exe
UninstallDisplayName=CadThumbs
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=CadThumbs-{#AppVersion}-setup

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#SourceDir}\cadthumbs.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#SourceDir}\CadThumbs.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\THIRD-PARTY-NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\CadThumbs Settings"; Filename: "{app}\CadThumbs.exe"

[Run]
Filename: "{app}\CadThumbs.exe"; Parameters: "--register {code:ScopeSwitch}"; Flags: runhidden; StatusMsg: "Turning on thumbnails..."
Filename: "{app}\CadThumbs.exe"; Description: "Open CadThumbs settings"; Flags: postinstall nowait skipifsilent unchecked

[UninstallRun]
Filename: "{app}\CadThumbs.exe"; Parameters: "--unregister {code:ScopeSwitch}"; Flags: runhidden; RunOnceId: "Unregister"

[Registry]
; the look-and-feel settings saved by the settings window
Root: HKCU; Subkey: "Software\CadThumbs"; Flags: dontcreatekey uninsdeletekey

[Code]
function ScopeSwitch(Param: String): String;
begin
  if IsAdminInstallMode then
    Result := '--machine'
  else
    Result := '';
end;
