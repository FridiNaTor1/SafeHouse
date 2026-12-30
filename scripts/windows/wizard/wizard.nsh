; Shared per-user setup UI. The template is compiled into NSIS, no UI helper runs on the PC.
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_RIGHT
!define MUI_HEADERIMAGE_BITMAP "${WIZARD_ART}"
!define MUI_HEADERIMAGE_BITMAP_STRETCH FitControl
!define MUI_HEADERIMAGE_UNBITMAP "${WIZARD_ART}"
!define MUI_HEADERIMAGE_UNBITMAP_STRETCH FitControl
!define MUI_BGCOLOR 0D1832
!define MUI_TEXTCOLOR FFFFFF
!define MUI_CUSTOMFUNCTION_GUIINIT WizardStyle
!define MUI_CUSTOMFUNCTION_UNGUIINIT un.WizardStyle
!define MUI_DIRECTORYPAGE_TEXT_TOP "$(Intro)"
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "$(Folder)"
!define MUI_PAGE_HEADER_TEXT "${WIZARD_APP}"
!define MUI_PAGE_HEADER_SUBTEXT "$(Subtitle)"
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ChooseOptions
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE SaveOptions
!insertmacro MUI_PAGE_DIRECTORY
!define MUI_PAGE_HEADER_TEXT "${WIZARD_APP}"
!define MUI_PAGE_HEADER_SUBTEXT "$(InProgress)"
!define MUI_INSTFILESPAGE_FINISHHEADER_TEXT "${WIZARD_APP}"
!define MUI_INSTFILESPAGE_FINISHHEADER_SUBTEXT "$(Done)"
!define MUI_PAGE_CUSTOMFUNCTION_SHOW ProgressStyle
!insertmacro MUI_PAGE_INSTFILES
!define MUI_UNCONFIRMPAGE_TEXT_TOP "$(un.Confirm)"
!define MUI_UNCONFIRMPAGE_TEXT_LOCATION "$(un.Folder)"
!define MUI_PAGE_HEADER_TEXT "${WIZARD_APP}"
!define MUI_PAGE_HEADER_SUBTEXT "$(un.Subtitle)"
!insertmacro MUI_UNPAGE_CONFIRM
!define MUI_PAGE_HEADER_TEXT "${WIZARD_APP}"
!define MUI_PAGE_HEADER_SUBTEXT "$(un.InProgress)"
!define MUI_INSTFILESPAGE_FINISHHEADER_TEXT "${WIZARD_APP}"
!define MUI_INSTFILESPAGE_FINISHHEADER_SUBTEXT "$(un.Done)"
!define MUI_PAGE_CUSTOMFUNCTION_SHOW un.ProgressStyle
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Dutch"
; Replace only the resources used by this wizard. Leave the NSIS engine unchanged.
ChangeUI IDD_INST "${WIZARD_LAYOUT}"
ChangeUI IDD_DIR "${WIZARD_LAYOUT}"
ChangeUI IDD_INSTFILES "${WIZARD_LAYOUT}"
ChangeUI IDD_UNINST "${WIZARD_LAYOUT}"
SetFont "Segoe UI" 9
InstallColors 283753 F7F9FD
ShowInstDetails show
ShowUninstDetails show

!macro Words Key English Dutch
  LangString ${Key} ${LANG_ENGLISH} "${English}"
  LangString ${Key} ${LANG_DUTCH} "${Dutch}"
!macroend
!insertmacro Words Folder "Installation folder" "Installatiemap"
!insertmacro Words Desktop "Create a desktop shortcut" "Snelkoppeling op het bureaublad maken"
!insertmacro Words Run "Open ${WIZARD_APP} when setup finishes" "${WIZARD_APP} openen na de installatie"
!insertmacro Words InProgress "Installing files…" "Bestanden installeren…"
!insertmacro Words Done "Installation complete" "Installatie voltooid"
!insertmacro Words un.Subtitle "Uninstall" "Verwijderen"
!insertmacro Words un.InProgress "Removing files…" "Bestanden verwijderen…"
!insertmacro Words un.Done "Uninstall complete" "Verwijderen voltooid"
!insertmacro Words un.Folder "Installed in" "Geïnstalleerd in"
!ifdef WIZARD_STUDIO
  !insertmacro Words Update "Update" "Bijwerken"
  !insertmacro Words Subtitle "Level editor and C++ toolkit" "Leveleditor en C++-tools"
  !insertmacro Words Intro "Build mods with the offline compiler, guides and sample projects.$\r$\nUse your own copy of Sly 3 to load game assets." "Maak mods met de offline compiler, handleidingen en voorbeeldprojecten.$\r$\nGebruik je eigen exemplaar van Sly 3 om spelbestanden te laden."
  !insertmacro Words un.Confirm "Remove SlyForge Studio and its build tools? Your saved projects and edited examples will be kept." "SlyForge Studio en de ontwikkeltools verwijderen? Je opgeslagen projecten en aangepaste voorbeelden blijven behouden."
!else
  !insertmacro Words Subtitle "Game launcher and mod support" "Launcher en modondersteuning"
  !insertmacro Words Intro "Your games, saves, mods and settings will be kept.$\r$\nTo add a game later, open SafeHouse and select your own disc image (ISO)." "Je spellen, opgeslagen voortgang, mods en instellingen blijven behouden.$\r$\nVoeg later een spel toe in SafeHouse met je eigen schijfkopie (ISO)."
  !insertmacro Words un.Confirm "Remove the launcher and game runtime? Your games, saves, mods and settings will be kept." "De launcher en de spelruntime verwijderen? Je spellen, opgeslagen voortgang, mods en instellingen blijven behouden."
!endif

Var AddDesktop
Var StartAfter
Var BodyFont
Var BodyBold
Var DisplayFont
!macro WizardStyleFunctions Prefix
Function ${Prefix}WizardStyle
  CreateFont $DisplayFont "Segoe UI" 21 700
  CreateFont $BodyFont "Segoe UI" 10 400
  CreateFont $BodyBold "Segoe UI" 10 600
  SendMessage $mui.Header.Text ${WM_SETFONT} $DisplayFont 0
  SendMessage $mui.Header.SubText ${WM_SETFONT} $BodyFont 0
  SetCtlColors $mui.Header.SubText C2D4FF 0D1832
  GetDlgItem $0 $HWNDPARENT 1700
  SendMessage $0 ${WM_SETFONT} $BodyBold 0
  SendMessage $0 ${WM_SETTEXT} 0 "STR:WINDOWS   /   v${VERSION}"
  SetCtlColors $0 FFD171 0D1832
  GetDlgItem $0 $HWNDPARENT 1039
  SetCtlColors $0 "" 0D1832
  GetDlgItem $0 $HWNDPARENT 1036
  SetCtlColors $0 "" ECAA47
  SendMessage $mui.Branding.Text ${WM_SETFONT} $BodyBold 0
  SetCtlColors $mui.Branding.Text 435573 transparent
  SendMessage $mui.Button.Next ${WM_SETFONT} $BodyBold 0
  SendMessage $mui.Button.Cancel ${WM_SETFONT} $BodyFont 0
  ShowWindow $mui.Button.Back ${SW_HIDE}
FunctionEnd
Function ${Prefix}ProgressStyle
  SendMessage $mui.InstFilesPage.Text ${WM_SETFONT} $BodyFont 0
  SetCtlColors $mui.InstFilesPage.Text 263853 transparent
FunctionEnd
!macroend
!insertmacro WizardStyleFunctions ""
!insertmacro WizardStyleFunctions "un."

Function ChooseOptions
  ShowWindow $mui.Button.Back ${SW_HIDE}
  SendMessage $mui.DirectoryPage.Text ${WM_SETFONT} $BodyFont 0
  SendMessage $mui.DirectoryPage.DirectoryBox ${WM_SETFONT} $BodyBold 0
  SetCtlColors $mui.DirectoryPage.Text 243650 transparent
  SetCtlColors $mui.DirectoryPage.DirectoryBox 172D54 transparent
  SetCtlColors $mui.DirectoryPage.SpaceRequired 4B5F7B transparent
  SetCtlColors $mui.DirectoryPage.SpaceAvailable 4B5F7B transparent
  GetDlgItem $0 $mui.DirectoryPage 1701
  GetDlgItem $1 $mui.DirectoryPage 1702
  !ifdef WIZARD_STUDIO
    ${If} $Mode == "Portable"
      ShowWindow $0 ${SW_HIDE}
      ShowWindow $1 ${SW_HIDE}
      Return
    ${EndIf}
  !endif
  SendMessage $0 ${WM_SETTEXT} 0 "STR:$(Desktop)"
  SendMessage $1 ${WM_SETTEXT} 0 "STR:$(Run)"
  SendMessage $0 ${WM_SETFONT} $BodyFont 0
  SendMessage $1 ${WM_SETFONT} $BodyFont 0
  SendMessage $0 ${BM_SETCHECK} $AddDesktop 0
  SendMessage $1 ${BM_SETCHECK} $StartAfter 0
  !ifdef WIZARD_STUDIO
    ReadRegStr $0 HKCU "${WIZARD_KEY}" "InstallLocation"
    ${If} $0 == $INSTDIR
    ${AndIf} ${FileExists} "$INSTDIR\${WIZARD_EXE}"
      SendMessage $mui.Button.Next ${WM_SETTEXT} 0 "STR:$(Update)"
      ; Registered updates must use the existing location.
      SendMessage $mui.DirectoryPage.Directory 0x00CF 1 0 ; EM_SETREADONLY
      EnableWindow $mui.DirectoryPage.BrowseButton 0
    ${EndIf}
  !else
    Call ShowInstallAction
  !endif
FunctionEnd

Function SaveOptions
  GetDlgItem $0 $mui.DirectoryPage 1701
  SendMessage $0 ${BM_GETCHECK} 0 0 $AddDesktop
  GetDlgItem $0 $mui.DirectoryPage 1702
  SendMessage $0 ${BM_GETCHECK} 0 0 $StartAfter
FunctionEnd

Function .onInstSuccess
  IfSilent done
  StrCmp $StartAfter 1 0 done
  SetOutPath "$INSTDIR\${WIZARD_DIR}"
  Exec '"$INSTDIR\${WIZARD_EXE}"'
  done:
FunctionEnd
