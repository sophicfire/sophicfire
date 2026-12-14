; Copyright (c) 2026 Wendong Wang
; SPDX-License-Identifier: MPL-2.0
; The Windows installer (Inno Setup 6), made by tools/release/package_windows.py. For this user alone: no administrator.
[Setup]
AppId={{6B0B6C7E-52E5-4C5E-9E0C-6E1B0C5F1D7A}
AppName=Sophicfire
AppVersion={#AppVersion}
AppPublisher=Sophicfire
AppPublisherURL=https://github.com/sophicfire/sophicfire
AppCopyright=Copyright (c) 2026 Wendong Wang
DefaultDirName={autopf}\Sophicfire
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.18362
SetupIconFile=..\..\assets\app\Sophicfire.ico
UninstallDisplayIcon={app}\Sophicfire.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"

[InstallDelete]
; An older version's libraries, so none stays behind.
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\nodepacks"

[Files]
Source: "{#AppFolder}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\Sophicfire"; Filename: "{app}\Sophicfire.exe"
Name: "{autodesktop}\Sophicfire"; Filename: "{app}\Sophicfire.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Sophicfire.exe"; Description: "{cm:LaunchProgram,Sophicfire}"; Flags: nowait postinstall skipifsilent
