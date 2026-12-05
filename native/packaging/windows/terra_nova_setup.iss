; SPDX-License-Identifier: GPL-2.0-or-later
; Inno Setup 6 Windows Installer Script for Terra Nova Native Control Center (ALU81A V1)

#ifndef MyAppVersion
  #define MyAppVersion "1.2.0"
#endif

[Setup]
AppId={{8D6B4F7A-91C2-4D3E-B50E-342DE40B0001}
AppName=Terra Nova Control Center
AppVersion={#MyAppVersion}
AppPublisher=Dark Project ALU81A Terra Nova Community
AppPublisherURL=https://github.com/justadudeinbulgaria/dark-project-alu81a-terra-nova-firmware
DefaultDirName={autopf}\Terra Nova Control Center
DefaultGroupName=Terra Nova Control Center
LicenseFile=..\..\..\LICENSE
OutputDir=..\..\dist
OutputBaseFilename=TerraNova-v{#MyAppVersion}-windows-x64-Setup
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
WizardStyle=modern
UninstallDisplayIcon={app}\terra-nova.exe

[Tasks]
Name: "desktopicon"; Description: "Create a &Desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked
Name: "autostart"; Description: "Launch silent low-power tray daemon at Windows login (--minimized)"; GroupDescription: "Background Daemon:"

[Files]
Source: "..\..\target\release\terra-nova.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\..\host\ghub_terra_nova_bridge.lua"; DestDir: "{app}\integrations"; Flags: ignoreversion
Source: "..\..\..\host\gamestate_integration_terranova.cfg"; DestDir: "{app}\integrations"; Flags: ignoreversion

[Icons]
Name: "{group}\Terra Nova Control Center"; Filename: "{app}\terra-nova.exe"
Name: "{group}\Uninstall Terra Nova Control Center"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Terra Nova Control Center"; Filename: "{app}\terra-nova.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "TerraNovaControl"; ValueData: """{app}\terra-nova.exe"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\terra-nova.exe"; Description: "Launch Terra Nova Control Center"; Flags: nowait postinstall skipifsilent
