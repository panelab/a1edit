; Windows installer for A1Edit, made by bin/package-windows.ps1 from the
; deployed dist\A1Edit folder:
;   iscc /DAppVersion=0.0.1-beta /DAppNumericVersion=0.0.1.0 /DSourceDir=dist\A1Edit /DOutputDir=dist /DArch=x64 bin\a1edit.iss

#ifndef AppVersion
  #define AppVersion "0.0.1-beta"
#endif
#ifndef AppNumericVersion
  #define AppNumericVersion "0.0.1.0"
#endif
; x64 or arm64: what the folder was built for.
#ifndef Arch
  #define Arch "x64"
#endif

[Setup]
AppId={{6F1C2A9E-4B7D-4E1A-9A1E-A1ED17000001}
AppName=A1Edit
AppVersion={#AppVersion}
VersionInfoVersion={#AppNumericVersion}
VersionInfoProductTextVersion={#AppVersion}
AppPublisher=Pane Labs
AppPublisherURL=https://github.com/panelab/a1edit
AppSupportURL=https://github.com/panelab/a1edit/issues
DefaultDirName={autopf}\A1Edit
DefaultGroupName=A1Edit
UninstallDisplayIcon={app}\a1edit.exe
#if Arch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; Closes a running A1Edit (an update asks it to quit first anyway).
CloseApplications=yes
LicenseFile={#SourceDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=A1Edit-{#AppVersion}-windows-{#Arch}-setup

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "associate"; Description: "Open .a1edit projects with A1Edit"; GroupDescription: "File types:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\A1Edit"; Filename: "{app}\a1edit.exe"
Name: "{group}\Uninstall A1Edit"; Filename: "{uninstallexe}"
Name: "{autodesktop}\A1Edit"; Filename: "{app}\a1edit.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.a1edit"; ValueType: string; ValueName: ""; ValueData: "A1Edit.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project"; ValueType: string; ValueName: ""; ValueData: "A1Edit project"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\a1edit.exe,0"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\A1Edit.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\a1edit.exe"" ""%1"""; Tasks: associate

[Run]
; a1edit.exe and the Qt DLLs are built with MSVC, so they need the Visual C++
; runtime. vc_redist.{#Arch}.exe is already shipped in the folder, but copying it
; there installs nothing: a machine whose MSVCP140.dll is older than the
; toolset A1Edit was built with crashes at startup with 0xc0000005 inside
; MSVCP140.dll -- the DLL loads, so there is no missing-dependency message,
; and the GPU guard then blames the graphics driver and falls back to software
; drawing before dying again. Install it before the first launch below.
; Exit codes are not checked by [Run], so the 1638 a newer runtime returns is
; harmless.
; Only when the machine's runtime is missing or older than the shipped one:
; vc_redist asks for administrator rights even when it has nothing to do,
; which held every per-user install and silent update on a UAC prompt.
Filename: "{app}\vc_redist.{#Arch}.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Microsoft Visual C++ runtime..."; Flags: waituntilterminated skipifdoesntexist; Check: RuntimeNeeded
Filename: "{app}\a1edit.exe"; Description: "{cm:LaunchProgram,A1Edit}"; Flags: nowait postinstall skipifsilent
; An update (WinSparkle runs this installer with /SILENT once A1Edit has
; closed, src\updater.h) starts A1Edit again, as the person, not as the
; administrator the install ran as.
Filename: "{app}\a1edit.exe"; Flags: nowait runasoriginaluser; Check: WizardSilent

[Code]
// The Visual C++ runtime this folder ships (vc_redist's file version) is
// newer than the one Windows records as installed, or none is.
function RuntimeNeeded: Boolean;
var
  Key: String;
  Installed, Major, Minor, Bld: Cardinal;
  FMajor, FMinor, FRev, FBuild: Word;
begin
  Result := True;
  if not GetVersionComponents(ExpandConstant('{app}\vc_redist.{#Arch}.exe'), FMajor, FMinor, FRev, FBuild) then
    Exit;
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\{#Arch}';
  if not (RegQueryDWordValue(HKLM64, Key, 'Installed', Installed) and (Installed = 1)
          and RegQueryDWordValue(HKLM64, Key, 'Major', Major)
          and RegQueryDWordValue(HKLM64, Key, 'Minor', Minor)
          and RegQueryDWordValue(HKLM64, Key, 'Bld', Bld)) then
    Exit;
  if Major <> FMajor then
    Result := Major < FMajor
  else if Minor <> FMinor then
    Result := Minor < FMinor
  else
    Result := Bld < FRev;
end;
