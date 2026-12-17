; Instalador de Windows de TxSound Smooth (Inno Setup 6)
; Se compila en GitHub Actions: iscc /DAppVersion=x.y.z installer\TXSmooth.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

#define Bundle "TxSound Smooth.vst3"

[Setup]
AppId={{6F1C2E4B-93A7-4D0B-9C2E-7A51B3D8E0F4}
AppName=TxSound Smooth
AppVersion={#AppVersion}
AppVerName=TxSound Smooth {#AppVersion}
AppPublisher=TxSound
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=Output
OutputBaseFilename=TxSound-Smooth-Setup-{#AppVersion}
UninstallDisplayName=TxSound Smooth
UninstallFilesDir={commonpf64}\TxSound\Smooth
WizardStyle=modern
SetupIconFile=..\common\Resources\logo\TxSound.ico
WizardImageFile=..\common\Resources\logo\asistente-164.bmp,..\common\Resources\logo\asistente-328.bmp
WizardSmallImageFile=..\common\Resources\logo\asistente-pequeno-*.bmp
Compression=lzma2
SolidCompression=yes
CloseApplications=yes

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
spanish.WelcomeLabel2=Se instalará el plugin VST3 TxSound Smooth {#AppVersion} en la carpeta estándar de plugins VST3:%n%n{commoncf64}\VST3%n%nCierra Nuendo (o tu DAW) antes de continuar.
spanish.FinishedLabel=TxSound Smooth se ha instalado. En Nuendo aparece en los efectos de inserción, fabricante TxSound (categoría EQ).

[InstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\{#Bundle}"

[Files]
Source: "..\build\TXSmooth_artefacts\Release\VST3\{#Bundle}\*"; DestDir: "{commoncf64}\VST3\{#Bundle}"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\{#Bundle}"
