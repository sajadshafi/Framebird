; Inno Setup script for the standalone Windows installer. Build it with
; scripts/build-installer.ps1, which passes FramebirdVersion, BinDir and OutDir.

#define AppName "Framebird"

[Setup]
; Never change AppId: Windows uses it to recognise upgrades of the same app.
AppId={{0F4F0C65-6B0D-4B7D-9E0A-3C1B7A5D2E41}
AppName={#AppName}
AppVersion={#FramebirdVersion}
AppVerName={#AppName} {#FramebirdVersion}
AppPublisher=Sajad Shafi
AppPublisherURL=https://framebird.sajadshafi.dev/
AppSupportURL=https://framebird.sajadshafi.dev/support/
VersionInfoVersion={#FramebirdVersion}.0
DefaultDirName={autopf}\{#AppName}
DisableProgramGroupPage=yes
; The virtual camera's media source is registered for the whole machine.
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
OutputDir={#OutDir}
OutputBaseFilename=Framebird-Setup-{#FramebirdVersion}-x64
SetupIconFile=..\resources\framebird.ico
UninstallDisplayIcon={app}\Framebird.exe
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "{#BinDir}\Framebird.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BinDir}\FramebirdCamera.dll"; DestDir: "{app}"; Flags: ignoreversion
; Connects Android phones over USB.
Source: "{#BinDir}\adb\*"; DestDir: "{app}\adb"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\Framebird.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\Framebird.exe"; Tasks: desktopicon

[Run]
; Virtual cameras need Windows 11. Setup is already elevated, so users aren't asked again.
Filename: "{app}\Framebird.exe"; Parameters: "--install-camera"; StatusMsg: "Setting up Framebird Camera..."; MinVersion: 10.0.22000; Flags: runhidden waituntilterminated
Filename: "{app}\Framebird.exe"; Description: "Open Framebird"; Flags: postinstall nowait skipifsilent runasoriginaluser

[UninstallRun]
Filename: "{app}\Framebird.exe"; Parameters: "--uninstall-camera"; RunOnceId: "RemoveFramebirdCamera"; MinVersion: 10.0.22000; Flags: runhidden waituntilterminated
