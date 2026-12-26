; Inno Setup script. Build with:
;   iscc /DVersion=0.1.0 /DExe=path\to\Mophoenix.exe installer\windows.iss
#ifndef Version
  #define Version "0.0.0"
#endif
#ifndef Exe
  #define Exe "..\build\bin\Mophoenix.exe"
#endif

[Setup]
AppId={{6D0B6C1E-6B0C-4B0E-9C55-3C2B0C1F7A52}
AppName=Mophoenix
AppVersion={#Version}
AppVerName=Mophoenix {#Version}
AppPublisher=Andoryu07
AppPublisherURL=https://github.com/Andoryu07/Mophoenix
AppSupportURL=https://github.com/Andoryu07/Mophoenix/issues
AppUpdatesURL=https://github.com/Andoryu07/Mophoenix/releases
DefaultDirName={autopf}\Mophoenix
DefaultGroupName=Mophoenix
DisableProgramGroupPage=yes
DisableWelcomePage=no
; Installs for the current user, so no administrator is needed.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
LicenseFile=..\LICENSE
SetupIconFile=mophoenix.ico
UninstallDisplayIcon={app}\Mophoenix.exe
UninstallDisplayName=Mophoenix
VersionInfoVersion={#Version}
WizardStyle=modern
WizardImageFile=wizard.bmp,wizard-large.bmp
WizardSmallImageFile=corner.bmp,corner-large.bmp
Compression=lzma2/max
SolidCompression=yes
ChangesAssociations=yes
CloseApplications=yes
OutputDir=..\dist
OutputBaseFilename=Mophoenix-Setup-{#Version}

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: associate; Description: "Open .mpn games with Mophoenix"; GroupDescription: "File types:"

[Files]
Source: "{#Exe}"; DestDir: "{app}"; DestName: "Mophoenix.exe"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion

[Icons]
Name: "{group}\Mophoenix"; Filename: "{app}\Mophoenix.exe"
Name: "{autodesktop}\Mophoenix"; Filename: "{app}\Mophoenix.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.mpn\OpenWithProgids"; ValueType: string; ValueName: "Mophoenix.Game"; ValueData: ""; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\.mpn"; ValueType: string; ValueData: "Mophoenix.Game"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Mophoenix.Game"; ValueType: string; ValueData: "mophun game"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Mophoenix.Game\DefaultIcon"; ValueType: string; ValueData: "{app}\Mophoenix.exe,-2"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\Mophoenix.Game\shell\open\command"; ValueType: string; ValueData: """{app}\Mophoenix.exe"" ""%1"""; Tasks: associate

[Run]
Filename: "{app}\Mophoenix.exe"; Description: "{cm:LaunchProgram,Mophoenix}"; Flags: nowait postinstall skipifsilent
