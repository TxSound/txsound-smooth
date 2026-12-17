; Instalador de Windows (edicion Pro, licencia *-pro) de TxSound Smooth Pro (Inno Setup 6)
; Se compila en GitHub Actions: iscc /DAppVersion=x.y.z installer\TXSmooth.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

#define Bundle "TxSound Smooth Pro.vst3"

[Setup]
AppId={{E17B16BD-4BAA-58CA-8938-9B963B6CFA0A}
AppName=TxSound Smooth Pro
AppVersion={#AppVersion}
AppVerName=TxSound Smooth Pro {#AppVersion}
AppPublisher=TxSound
DefaultDirName={commoncf64}\VST3
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=Output
OutputBaseFilename=TxSound-Smooth-Pro-Setup-{#AppVersion}
UninstallDisplayName=TxSound Smooth Pro
UninstallFilesDir={commonpf64}\TxSound\Smooth Pro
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
spanish.WelcomeLabel2=Se instalará el plugin VST3 TxSound Smooth Pro {#AppVersion} en la carpeta estándar de plugins VST3:%n%n{commoncf64}\VST3%n%nCierra Nuendo (o tu DAW) antes de continuar.
spanish.FinishedLabel=TxSound Smooth Pro se ha instalado. En Nuendo aparece en los efectos de inserción, fabricante TxSound (categoría EQ).

[InstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\{#Bundle}"

[Files]
Source: "..\build\TXSmoothPro_artefacts\Release\VST3\{#Bundle}\*"; DestDir: "{commoncf64}\VST3\{#Bundle}"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\{#Bundle}"
