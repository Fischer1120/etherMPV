[Setup]
AppId=org.mpvdesktop.player
AppName=etherMPV
SetupIconFile=etherMPV.ico
AppVersion=0.2.0
VersionInfoVersion=0.2.0.0
DefaultDirName={localappdata}\Programs\etherMPV
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\out
OutputBaseFilename=etherMPV-Windows-x64-Setup
Compression=lzma2/fast
SolidCompression=yes
ChangesAssociations=yes
UninstallDisplayIcon={app}\etherMPV.exe

[Files]
Source: "..\..\out\portable\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{userprograms}\etherMPV"; Filename: "{app}\etherMPV.exe"

[Registry]
Root: HKCU; Subkey: "Software\Classes\mpvdesktop"; ValueType: string; ValueData: "URL:etherMPV"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\mpvdesktop"; ValueName: "URL Protocol"; ValueType: string; ValueData: ""
Root: HKCU; Subkey: "Software\Classes\mpvdesktop\shell\open\command"; ValueType: string; ValueData: """{app}\etherMPV.exe"" ""%1"""
