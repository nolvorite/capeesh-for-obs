; Windows installer for Capeesh Captions (Inno Setup 6: https://jrsoftware.org/isinfo.php)
;
; 1. Build:    cmake --preset windows-x64-vs2026-release
;              cmake --build --preset windows-x64-vs2026-release
;              (the release build: capeesh.cc, no Advanced section; not your test build in build_x64)
; 2. Stage:    cmake --install build_release_x64 --config RelWithDebInfo --prefix release\RelWithDebInfo
; 3. Package:  "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\capeesh-captions.iss
;
; Makes release\capeesh-captions-windows-x64-setup.exe, which installs the plugin where OBS looks for plugins
; (C:\ProgramData\obs-studio\plugins\capeesh-captions). Keep AppVersion in step with buildspec.json.
;
; The file name has no version on purpose: attached to each GitHub release under this same name, it's always at
; https://github.com/nolvorite/capeesh-for-obs/releases/latest/download/capeesh-captions-windows-x64-setup.exe
; (the direct download link on the README and the Capeesh article).

#define AppName "Capeesh Captions for OBS"
#define AppVersion "0.2.0"

[Setup]
AppId={{DF590F23-D16A-4F6E-992C-F20CFCFE91A0}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=Capeesh
AppPublisherURL=https://capeesh.cc
AppSupportURL=https://capeesh.cc
DefaultDirName={commonappdata}\obs-studio\plugins\capeesh-captions
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; The terms page shows a short notice; the full GPL text is installed next to the plugin as LICENSE.txt
LicenseFile=license-notice.txt
OutputDir=..\release
OutputBaseFilename=capeesh-captions-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName}
CloseApplications=yes
CloseApplicationsFilter=obs64.exe

[Messages]
FinishedLabel=Capeesh Captions is installed. Open OBS and find the panel under Docks → Capeesh Captions.

[Files]
Source: "..\release\RelWithDebInfo\capeesh-captions\*"; DestDir: "{app}"; Excludes: "*.pdb"; Flags: recursesubdirs ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
