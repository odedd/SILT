; Inno Setup script for SILT (64-bit Windows).
;   iscc /DAppVersion=1.0.0 /DArtefacts=..\..\build\Silt_artefacts\Release packaging\windows\silt.iss
; Output: dist\SILT-<version>-Windows.exe

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef Artefacts
  #define Artefacts "..\..\build\Silt_artefacts\Release"
#endif

[Setup]
AppId={{6C0E5B7A-2B0D-4E63-9C55-5117C0DE0001}
AppName=SILT
AppVersion={#AppVersion}
AppPublisher=ClassPlugin
DefaultDirName={autopf}\ClassPlugin\SILT
DefaultGroupName=SILT
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\dist
OutputBaseFilename=SILT-{#AppVersion}-Windows
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=SILT {#AppVersion}

[Types]
Name: "full"; Description: "VST3 plug-in and standalone app"
Name: "custom"; Description: "Choose components"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plug-in (Common Files\VST3)"; Types: full custom
Name: "app"; Description: "Standalone app"; Types: full custom

[Files]
; A VST3 on Windows is a folder bundle; hosts scan Common Files\VST3.
Source: "{#Artefacts}\VST3\SILT.vst3\*"; DestDir: "{commoncf64}\VST3\SILT.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\Standalone\SILT.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion

[Icons]
Name: "{group}\SILT"; Filename: "{app}\SILT.exe"; Components: app

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\SILT.vst3"
