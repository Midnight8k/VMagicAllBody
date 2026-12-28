; Installer for VMagic All Body (Inno Setup 6). Built by tools\package.ps1, which passes:
;   /DAppVersion=<version>  /DSourceDir=<packaged folder>  /DOutputDir=<where the setup goes>
; Installs for the current user only, so Windows does not ask for an administrator.
#ifndef AppVersion
  #error Run tools\package.ps1, which passes AppVersion, SourceDir and OutputDir
#endif
#define AppName "VMagic All Body"
#define AppExe "VMagicAllBody.exe"

[Setup]
; Never change the AppId: it is how an update finds the installed version.
AppId={{B7C0E0B4-6C0B-4B53-9A55-0E6E0C1D7A42}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Midnight8k
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\VMagicAllBody
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
; The app holds this while it runs (src\app\SingleInstance.cpp), so Setup asks to close it first.
AppMutex=VMagicAllBody.SingleInstance
CloseApplications=no
SetupIconFile=..\resources\app_icon.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=VMagicAllBody-{#AppVersion}-setup
ShowLanguageDialog=auto
; Explorer learns about .vmabext files at once.
ChangesAssociations=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "pt_BR"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"
; Default.isl first: it fills in what the Chinese file does not have.
Name: "zh_CN"; MessagesFile: "compiler:Default.isl,ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; Tasks: desktopicon

; Double-clicking an extension opens the app, which asks before it installs anything.
[Registry]
Root: HKCU; Subkey: "Software\Classes\.vmabext"; ValueType: string; ValueData: "VMagicAllBody.Extension"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\VMagicAllBody.Extension"; ValueType: string; ValueData: "{#AppName} extension"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\VMagicAllBody.Extension\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"
Root: HKCU; Subkey: "Software\Classes\VMagicAllBody.Extension\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" --install-extension ""%1"""

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

; Logs, crash reports and installed extensions go with the app. The user's settings and what the extensions
; saved (extension-data) stay, ready for a reinstall.
[UninstallDelete]
Type: filesandordirs; Name: "{localappdata}\VMagicAllBody\logs"
Type: filesandordirs; Name: "{localappdata}\VMagicAllBody\crashes"
Type: filesandordirs; Name: "{localappdata}\VMagicAllBody\extensions"
Type: dirifempty; Name: "{localappdata}\VMagicAllBody"
