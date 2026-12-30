Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!include "Sections.nsh"
!include "WinVer.nsh"

; SafeHouse was called ProjectCane until 2026-11-03. Setup uses new registry keys and a new default folder, so an old
; ProjectCane installation stays as it is (uninstall it from Windows Settings; its uninstaller keeps AppData). The
; games' data folder is %LOCALAPPDATA%\SafeHouse since 2026-11-10: the launcher moves an old %LOCALAPPDATA%\ProjectCane
; there at its first start (platform/user_folders.h), so installed games and saves carry over. Settings > Games
; "Install games to" puts new installations on another drive.
;
; Kept deliberately small, so that the setup does nothing a malware scanner's behaviour report would list beyond
; installing files:
;   - per user, never elevated (RequestExecutionLevel user; the manifest NSIS writes says asInvoker), into
;     %LOCALAPPDATA%\Programs\SafeHouse
;   - no plugin DLLs at all (no System / nsDialogs / nsExec: nothing is unpacked into %TEMP% and loaded), so no
;     Welcome / Finish pages (nsDialogs) and no x64.nsh (System); the OS checks are WinVer.nsh (built in) and the
;     environment
;   - one registry key: the per-user Apps & features entry (HKCU ...\Uninstall\SafeHouse); no file associations, shell
;     extensions, startup entries, services or scheduled tasks
;   - standard LZMA compression of NSIS (no executable packer such as UPX)
;   - the uninstaller removes exactly the files setup installed, its shortcuts and that key (and, from installations
;     before 2026-11-17, HKCU Software\SafeHouse\Launcher); AppData (games, saves, settings) is never touched
;   - Authenticode: scripts/windows/sign.py signs the uninstaller and the setup when a certificate is configured
!define APP_NAME "SafeHouse"
!ifndef SETUP_PUBLISHER
  !define SETUP_PUBLISHER "SafeHouse contributors"
!endif
!ifndef SETUP_WEBSITE
  !define SETUP_WEBSITE "https://github.com/FridiNaTor1/SafeHouse"
!endif
!ifndef ARCH
  !define ARCH "x86_64"
!endif
; (written by setups before 2026-11-17; only removed by the uninstaller now)
!define LEGACY_APP_KEY "Software\SafeHouse\Launcher"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SafeHouse"

Name "${APP_NAME}"
BrandingText "${SETUP_PUBLISHER}"
OutFile "${OUTPUT_EXE}"
InstallDir "$LOCALAPPDATA\Programs\SafeHouse"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 32
SetOverwrite on
CRCCheck force
ManifestDPIAware true
ManifestSupportedOS Win10
VIProductVersion "${VERSION}.0"
VIFileVersion "${VERSION}.0"
VIAddVersionKey /LANG=1033 "CompanyName" "${SETUP_PUBLISHER}"
VIAddVersionKey /LANG=1033 "Author" "${SETUP_PUBLISHER}"
VIAddVersionKey /LANG=1033 "ProductName" "SafeHouse"
VIAddVersionKey /LANG=1033 "FileDescription" "SafeHouse Setup"
VIAddVersionKey /LANG=1033 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "InternalName" "SafeHouse-Setup"
VIAddVersionKey /LANG=1033 "OriginalFilename" "SafeHouse-Launcher-Windows-${ARCH}-Setup.exe"
VIAddVersionKey /LANG=1033 "LegalCopyright" "SafeHouse contributors"
; Authenticode (scripts/windows/sign.py; a no-op without a certificate): the uninstaller, then the setup
!ifdef SIGN_COMMAND
  !uninstfinalize '${SIGN_COMMAND} "%1"' = 0
  !finalize '${SIGN_COMMAND} "%1"' = 0
!endif

!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"
!ifdef WIZARD_LAYOUT
  !define WIZARD_APP "SafeHouse"
  !define WIZARD_EXE "bin\safehouse.exe"
  !define WIZARD_DIR "bin"
  !define WIZARD_KEY "${UNINSTALL_KEY}"
  !include "${__FILEDIR__}\wizard\wizard.nsh"
!else
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_TEXT_TOP "$(SetupIntro)"
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ShowInstallAction
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Dutch"
LangString SetupIntro ${LANG_ENGLISH} "Install SafeHouse ${VERSION} for your Windows account. No administrator rights are needed. Your games, saves and settings stay in AppData. To add a game, use your own disc image (ISO)."
LangString SetupIntro ${LANG_DUTCH} "Installeer SafeHouse ${VERSION} voor je Windows-account. Je hebt geen beheerdersrechten nodig. Je spellen, voortgang en instellingen blijven in AppData. Gebruik je eigen schijfkopie (ISO) om een spel toe te voegen."
!endif
Var Parameters
Var OptionValue
Var HadDesktopShortcut
Var RegisteredDir
Var InstalledVersion
Var InstallAction
Var UnknownVersion

!macro SetupWords Key English Dutch
  LangString ${Key} ${LANG_ENGLISH} "${English}"
  LangString ${Key} ${LANG_DUTCH} "${Dutch}"
!macroend
!insertmacro SetupWords UpgradeButton "Update" "Bijwerken"
!insertmacro SetupWords RepairButton "Repair" "Herstellen"
!insertmacro SetupWords DowngradeButton "Downgrade" "Terugzetten"
!insertmacro SetupWords ReplaceButton "Replace" "Vervangen"
!insertmacro SetupWords UpgradeText "Update SafeHouse from $InstalledVersion to ${VERSION}." "SafeHouse bijwerken van $InstalledVersion naar ${VERSION}."
!insertmacro SetupWords RepairText "SafeHouse ${VERSION} is already installed. You can repair this version." "SafeHouse ${VERSION} is al geïnstalleerd. Je kunt deze versie herstellen."
!insertmacro SetupWords DowngradeText "SafeHouse $InstalledVersion is installed. Version ${VERSION} is older." "SafeHouse $InstalledVersion is geïnstalleerd. Versie ${VERSION} is ouder."
!insertmacro SetupWords ReplaceText "The installed version is unknown. This setup installs SafeHouse ${VERSION}." "De geïnstalleerde versie is onbekend. Je installeert SafeHouse ${VERSION}."
!insertmacro SetupWords KeepData "Your games, saves, mods and settings will be kept." "Je spellen, voortgang, mods en instellingen blijven behouden."
!insertmacro SetupWords ConfirmDowngrade "Downgrade SafeHouse from $InstalledVersion to the older version ${VERSION}?" "SafeHouse terugzetten van $InstalledVersion naar de oudere versie ${VERSION}?"
!insertmacro SetupWords ConfirmReplace "Setup could not verify the installed version. SafeHouse ${VERSION} may be older. Install it anyway?" "De geïnstalleerde versie is onbekend. SafeHouse ${VERSION} kan ouder zijn. Toch installeren?"
!insertmacro SetupWords PortableFolder "Choose another folder. This folder contains a portable copy." "Kies een andere map. Deze map bevat een draagbare versie."
!insertmacro SetupWords LauncherSection "Launcher and Start Menu shortcut" "Launcher en snelkoppeling in Start"
!ifndef WIZARD_LAYOUT
  !insertmacro SetupWords Intro "Choose a folder for SafeHouse ${VERSION}." "Kies een map voor SafeHouse ${VERSION}."
  !insertmacro SetupWords DesktopSection "Desktop shortcut" "Bureaubladsnelkoppeling"
  !insertmacro SetupWords LauncherDescription "Install the launcher, game runtime and extractor, and add SafeHouse to the Start Menu." "Installeer de launcher, spelruntime en uitpaktool en voeg SafeHouse toe aan Start."
  !insertmacro SetupWords DesktopDescription "Also add a SafeHouse shortcut to your desktop." "Maak ook een snelkoppeling naar SafeHouse op je bureaublad."
  !insertmacro SetupWords LaunchNow "SafeHouse is installed. Start it now?" "SafeHouse is geïnstalleerd. Nu starten?"
!endif

Function ReadInstallLocation
  ReadRegStr $RegisteredDir HKCU "${UNINSTALL_KEY}" "InstallLocation"
  ${If} $RegisteredDir == ""
    ReadRegStr $RegisteredDir HKCU "${LEGACY_APP_KEY}" "InstallLocation"
  ${EndIf}
FunctionEnd

; Only compare canonical release numbers. Never interpret empty fields, signs or
; suffixes as zero. Each Windows version field is an unsigned 16-bit integer.
Function ReadRegisteredVersion
  ReadRegStr $InstalledVersion HKCU "${UNINSTALL_KEY}" "DisplayVersion"
  ${WordFind} "$InstalledVersion" "." "+1" $0
  ${WordFind} "$InstalledVersion" "." "+2" $1
  ${WordFind} "$InstalledVersion" "." "+3" $2
  IntOp $0 $0 & 0xFFFF
  IntOp $1 $1 & 0xFFFF
  IntOp $2 $2 & 0xFFFF
  ${If} $InstalledVersion == "$0.$1.$2.0"
    StrCpy $InstalledVersion "$0.$1.$2"
  ${ElseIf} $InstalledVersion != "$0.$1.$2"
    StrCpy $InstalledVersion ""
  ${EndIf}
FunctionEnd

; $R0 is the folder under inspection. Prefer the higher of Apps & features and
; the launcher's version resource in case one was updated without the other.
Function CheckLauncherVersion
  IfFileExists "$R0\bin\safehouse.exe" 0 done
  ${GetFileVersion} "$R0\bin\safehouse.exe" $0
  ${If} $0 == ""
    ${If} $R0 != $RegisteredDir
    ${OrIf} $InstalledVersion == ""
      StrCpy $UnknownVersion 1
    ${EndIf}
  ${Else}
    StrCpy $1 $0 2 -2
    ${If} $1 == ".0"
      StrCpy $0 $0 -2
    ${EndIf}
    ${VersionCompare} "$0" "$InstalledVersion" $1
    ${If} $InstalledVersion == ""
    ${OrIf} $1 == 1
      StrCpy $InstalledVersion $0
    ${EndIf}
  ${EndIf}
  done:
FunctionEnd

Function DetectInstallAction
  StrCpy $InstalledVersion ""
  StrCpy $UnknownVersion 0
  ; Setup replaces the single per-user registration and shortcuts even when
  ; another folder is chosen. Check both installations, also with /D=.
  Call ReadInstallLocation
  ${If} $RegisteredDir != ""
    Call ReadRegisteredVersion
    StrCpy $R0 $RegisteredDir
    Call CheckLauncherVersion
  ${EndIf}
  ${If} $INSTDIR != $RegisteredDir
    StrCpy $R0 $INSTDIR
    Call CheckLauncherVersion
  ${EndIf}
  StrCpy $InstallAction "install"
  ${If} $InstalledVersion != ""
    ${VersionCompare} "${VERSION}" "$InstalledVersion" $0
    ${If} $0 == 1
      StrCpy $InstallAction "upgrade"
    ${ElseIf} $0 == 2
      StrCpy $InstallAction "downgrade"
    ${Else}
      StrCpy $InstallAction "repair"
    ${EndIf}
  ${EndIf}
  ${If} $UnknownVersion == 1
  ${AndIf} $InstallAction != "downgrade"
    StrCpy $InstallAction "unknown"
  ${EndIf}
  ClearErrors
FunctionEnd

Function ShowInstallAction
  Call DetectInstallAction
  StrCpy $0 "$(^InstallBtn)"
  StrCpy $1 "$(Intro)"
  ${If} $InstallAction == "upgrade"
    StrCpy $0 "$(UpgradeButton)"
    StrCpy $1 "$(UpgradeText)$\r$\n$(KeepData)"
  ${ElseIf} $InstallAction == "repair"
    StrCpy $0 "$(RepairButton)"
    StrCpy $1 "$(RepairText)$\r$\n$(KeepData)"
  ${ElseIf} $InstallAction == "downgrade"
    StrCpy $0 "$(DowngradeButton)"
    StrCpy $1 "$(DowngradeText)$\r$\n$(KeepData)"
  ${ElseIf} $InstallAction == "unknown"
    StrCpy $0 "$(ReplaceButton)"
    StrCpy $1 "$(ReplaceText)$\r$\n$(KeepData)"
  ${EndIf}
  IfFileExists "$INSTDIR\portable.txt" 0 +2
    StrCpy $1 "$(PortableFolder)"
  SendMessage $mui.Button.Next ${WM_SETTEXT} 0 "STR:$0"
  SendMessage $mui.DirectoryPage.Text ${WM_SETTEXT} 0 "STR:$1"
FunctionEnd

Function .onVerifyInstDir
  ${If} $mui.DirectoryPage != ""
    Call ShowInstallAction
  ${EndIf}
  IfFileExists "$INSTDIR\portable.txt" 0 done
  Abort
  done:
FunctionEnd

Section "$(LauncherSection)" LauncherFiles
  SectionIn RO
  ; Also guard silent installs, where the directory page is skipped.
  IfFileExists "$INSTDIR\portable.txt" 0 +4
    MessageBox MB_OK|MB_ICONSTOP "$(PortableFolder)" /SD IDOK
    SetErrorLevel 2
    Quit
  ; Re-read the final target before any writes. A silent run cannot consent.
  Call DetectInstallAction
  ${If} $InstallAction == "downgrade"
    StrCpy $0 "$(ConfirmDowngrade)"
  ${ElseIf} $InstallAction == "unknown"
    StrCpy $0 "$(ConfirmReplace)"
  ${Else}
    Goto version_checked
  ${EndIf}
  IfSilent declined
  MessageBox MB_YESNO|MB_ICONEXCLAMATION|MB_DEFBUTTON2 "$0" /SD IDNO IDYES version_checked
  declined:
    SetErrorLevel 3
    Quit
  version_checked:
  ; Check all executable files before changing the installed application.
  !include "${CHECK_LOCKS}"
  SetOutPath "$INSTDIR"
  !include "${PAYLOAD_FILES}"
  IfErrors install_failed
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\SafeHouse"
  SetOutPath "$INSTDIR\bin"
  CreateShortcut "$SMPROGRAMS\SafeHouse\SafeHouse.lnk" "$INSTDIR\bin\safehouse.exe" "" "$INSTDIR\bin\safehouse.exe" 0
  CreateShortcut "$SMPROGRAMS\SafeHouse\Uninstall SafeHouse.lnk" "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "SafeHouse"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${SETUP_PUBLISHER}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "URLInfoAbout" "${SETUP_WEBSITE}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\bin\safehouse.exe,0"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
  WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '$\"$INSTDIR\Uninstall.exe$\" /S'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
  Goto installed
  install_failed:
    MessageBox MB_OK|MB_ICONSTOP "Installation failed. Close SafeHouse and check that the installation folder is writable, then run setup again." /SD IDOK
    SetErrorLevel 2
    Quit
  installed:
SectionEnd

!ifdef WIZARD_LAYOUT
Section -DesktopShortcut
  StrCmp $AddDesktop 1 0 omit_shortcut
!else
Section /o "$(DesktopSection)" DesktopShortcut
!endif
  CreateShortcut "$DESKTOP\SafeHouse.lnk" "$INSTDIR\bin\safehouse.exe" "" "$INSTDIR\bin\safehouse.exe" 0
!ifdef WIZARD_LAYOUT
  Goto desktop_finished
  omit_shortcut:
    StrCmp $HadDesktopShortcut 1 0 desktop_finished
    Delete "$DESKTOP\SafeHouse.lnk"
  desktop_finished:
SectionEnd
!else
SectionEnd

Section -DesktopShortcutRemoved
  ; (only our own shortcut, and only when it was there and the player unticked it)
  ${IfNot} ${SectionIsSelected} ${DesktopShortcut}
  ${AndIf} $HadDesktopShortcut = 1
    Delete "$DESKTOP\SafeHouse.lnk"
  ${EndIf}
SectionEnd

; Instead of a Finish page (it needs the nsDialogs plugin): offer to start SafeHouse. Silent installs (/S) do not.
Function .onInstSuccess
  MessageBox MB_YESNO|MB_ICONQUESTION "$(LaunchNow)" /SD IDNO IDNO done
    Exec '"$INSTDIR\bin\safehouse.exe"'
  done:
FunctionEnd

!endif

Function .onInit
  ; The PC's processor without the System plugin: setup is a 32-bit program, so Windows tells a 64-bit PC's
  ; architecture in PROCESSOR_ARCHITEW6432 (AMD64 or ARM64); it is empty on 32-bit Windows.
  ReadEnvStr $0 PROCESSOR_ARCHITEW6432
  ${If} $0 == ""
    ReadEnvStr $0 PROCESSOR_ARCHITECTURE
  ${EndIf}
!if "${ARCH}" == "arm64"
  ${If} $0 != "ARM64"
    MessageBox MB_OK|MB_ICONSTOP "This SafeHouse setup is for Windows on ARM PCs. Download SafeHouse-Launcher-Windows-x86_64-Setup.exe for this PC." /SD IDOK
    SetErrorLevel 1
    Quit
  ${EndIf}
!else
  ; (Windows 11 on ARM runs x64 programs too)
  ${If} $0 != "AMD64"
  ${AndIf} $0 != "ARM64"
    MessageBox MB_OK|MB_ICONSTOP "SafeHouse requires 64-bit Windows 10 or later." /SD IDOK
    SetErrorLevel 1
    Quit
  ${EndIf}
!endif
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "SafeHouse requires Windows 10 or later." /SD IDOK
    SetErrorLevel 1
    Quit
  ${EndIf}
  SetShellVarContext current
  SetRegView 64
  ; An update goes into the folder of the existing installation (its Apps & features entry; older setups also kept it
  ; in the legacy key).
  ${If} $INSTDIR == "$LOCALAPPDATA\Programs\SafeHouse"
    Call ReadInstallLocation
    ${If} $RegisteredDir != ""
      StrCpy $INSTDIR $RegisteredDir
    ${EndIf}
  ${EndIf}
  ; The desktop shortcut stays ticked when the installation has one.
  !ifdef WIZARD_LAYOUT
    StrCpy $StartAfter 0
    StrCpy $AddDesktop 0
  !endif
  StrCpy $HadDesktopShortcut 0
  ${If} ${FileExists} "$DESKTOP\SafeHouse.lnk"
    StrCpy $HadDesktopShortcut 1
    !ifdef WIZARD_LAYOUT
      StrCpy $AddDesktop 1
    !else
      !insertmacro SelectSection ${DesktopShortcut}
    !endif
  ${EndIf}
  ${GetParameters} $Parameters
  ClearErrors
  ${GetOptions} $Parameters "/DESKTOP" $OptionValue
  ${IfNot} ${Errors}
    !ifdef WIZARD_LAYOUT
      StrCpy $AddDesktop 1
    !else
      !insertmacro SelectSection ${DesktopShortcut}
    !endif
  ${EndIf}
FunctionEnd

!ifndef WIZARD_LAYOUT
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${LauncherFiles} "$(LauncherDescription)"
  !insertmacro MUI_DESCRIPTION_TEXT ${DesktopShortcut} "$(DesktopDescription)"
!insertmacro MUI_FUNCTION_DESCRIPTION_END
!endif

Function un.onInit
  SetShellVarContext current
  SetRegView 64
FunctionEnd

Section "Uninstall"
  ; Delete only files shipped by setup. Preserve all AppData game/user files.
  !include "${CHECK_LOCKS}"
  !include "${UNINSTALL_FILES}"
  ; What the launcher's updater leaves between an update and the next start (launcher/update.h).
  RMDir /r "$INSTDIR\.update"
  Delete "$DESKTOP\SafeHouse.lnk"
  Delete "$SMPROGRAMS\SafeHouse\SafeHouse.lnk"
  Delete "$SMPROGRAMS\SafeHouse\Uninstall SafeHouse.lnk"
  RMDir "$SMPROGRAMS\SafeHouse"
  DeleteRegKey HKCU "${UNINSTALL_KEY}"
  DeleteRegKey HKCU "${LEGACY_APP_KEY}"
  DeleteRegKey /ifempty HKCU "Software\SafeHouse"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
