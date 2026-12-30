Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"
!include "WinVer.nsh"

!define APPKEY "Software\SlyForgeStudio"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SlyForgeStudio"
!define CLASS "SlyForgeStudio.Project"
!define APPROOT "$LOCALAPPDATA\Programs\SlyForge Studio"
!define STAMP "$INSTDIR\.slyforge-studio.ini"
!define FAMILY "SlyForge.Studio.Windows.x64"
!define PUBLISHER "Mr-Shakos"
!define PROJECT_URL "https://github.com/Mr-Shakos/SafeHouse"
BrandingText "${PUBLISHER}"
Name "${PRODUCT_NAME}"
OutFile "${OUTFILE}"
VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "Author" "${PUBLISHER}"
VIAddVersionKey "Publisher" "${PUBLISHER}"
VIAddVersionKey "FileDescription" "${PRODUCT_NAME} Setup"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${FILE_VERSION}"
VIAddVersionKey "LegalCopyright" "SlyForge Studio contributors"
InstallDir "${APPROOT}"
InstallDirRegKey HKCU "${APPKEY}" "InstallDirectory"
RequestExecutionLevel user
SetCompressor /FINAL zlib
SetDatablockOptimize off
ManifestDPIAware true
ManifestSupportedOS Win10
!define MUI_ICON "${PUBLISH}\SlyForge.Project.ico"
!define MUI_UNICON "${PUBLISH}\SlyForge.Project.ico"
!define WIZARD_STUDIO
!define WIZARD_APP "SlyForge Studio"
!define WIZARD_EXE "SlySdk.exe"
!define WIZARD_DIR "."
!define WIZARD_KEY "${UNKEY}"
Var HadDesktop
Var Mode
Var Reinstall
!include "${__FILEDIR__}\wizard\wizard.nsh"
!macro StopHere error
    SetErrorLevel 1
    MessageBox MB_ICONSTOP|MB_OK "${error}" /SD IDOK
    Abort
!macroend

!macro SetupGuards Prefix
Function ${Prefix}VerifyPath
    Exch $R4
    Push $R5
    System::Call 'kernel32::GetFileAttributesW(w R4) i.R5'
    ${If} $R5 != -1
        IntOp $R5 $R5 & 0x400
        ${If} $R5 != 0
            !insertmacro StopHere "A linked file or folder prevents safe installation or removal. Check $R4."
        ${EndIf}
    ${EndIf}
    Pop $R5
    Pop $R4
FunctionEnd

Function ${Prefix}VerifyRoot
    System::Call 'kernel32::GetFullPathNameW(w "$INSTDIR", i ${NSIS_MAX_STRLEN}, w .R1, p 0) i.R0'
    ${If} $R0 < 1
    ${OrIf} $R0 >= ${NSIS_MAX_STRLEN}
        !insertmacro StopHere "Could not resolve the installation path."
    ${EndIf}
    StrCpy $INSTDIR $R1
    StrLen $0 $INSTDIR
    ${If} $0 < 4
    ${OrIf} $0 > ${MAXROOT}
        !insertmacro StopHere "Select a separate, short installation folder on a local drive."
    ${EndIf}
    StrCpy $0 $INSTDIR 2 1
    ${If} $0 != ":\"
        !insertmacro StopHere "Choose a local installation folder."
    ${EndIf}
    StrCpy $1 "$INSTDIR"
root_parent:
    Push "$1"
    Call ${Prefix}VerifyPath
    ${GetParent} "$1" $2
    StrLen $3 $2
    StrCpy $1 $2
    IntCmp $3 3 root_done root_done root_parent
root_done:
    Push "${STAMP}"
    Call ${Prefix}VerifyPath
FunctionEnd

Function ${Prefix}VerifyEntries
    ; Check every owned parent directory and file before writing or deleting.
    InitPluginsDir
    SetOutPath "$PLUGINSDIR"
    File /oname=owned.txt "${OWNED}"
    ClearErrors
    FileOpen $4 "$PLUGINSDIR\owned.txt" r
    IfErrors entries_failed
entries_loop:
    ClearErrors
    FileRead $4 $5
    IfErrors entries_end
    StrCpy $5 $5 -2
    Push "$INSTDIR\$5"
    Call ${Prefix}VerifyPath
    Goto entries_loop
entries_end:
    FileClose $4
    Return
entries_failed:
    !insertmacro StopHere "Could not verify the installation folder."
FunctionEnd
!macroend
!insertmacro SetupGuards ""
!insertmacro SetupGuards "un."

Function .onInit
    ${IfNot} ${RunningX64}
        !insertmacro StopHere "SlyForge Studio requires 64-bit Windows."
    ${EndIf}
    SetShellVarContext current
    StrCpy $Mode "Installed"
    StrCpy $AddDesktop 0
    StrCpy $HadDesktop 0
    StrCpy $StartAfter 0
    ${If} ${FileExists} "$DESKTOP\SlyForge Studio.lnk"
        StrCpy $AddDesktop 1
        StrCpy $HadDesktop 1
    ${EndIf}
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/PORTABLE" $1
    ${IfNot} ${Errors}
        ${If} $1 != ""
            !insertmacro StopHere "Use /PORTABLE without a value and put /D= followed by a separate folder last."
        ${EndIf}
        StrCpy $Mode "Portable"
    ${EndIf}
FunctionEnd

Function CheckDestination
    Call VerifyRoot
    ReadRegStr $0 HKCU "${APPKEY}" "InstallDirectory"
    ${If} $Mode == "Portable"
        ${If} $INSTDIR == $0
        ${OrIf} $INSTDIR == "${APPROOT}"
            !insertmacro StopHere "Portable Setup requires a separate folder. Pass /D= as the final argument."
        ${EndIf}
    ${ElseIf} $0 != ""
    ${AndIf} $0 != $INSTDIR
    ${AndIf} ${FileExists} "$0\SlySdk.exe"
        !insertmacro StopHere "Update the registered copy in $0 or uninstall it before changing its location."
    ${EndIf}
    StrCpy $Reinstall "0"
    ${If} ${FileExists} "${STAMP}"
        ReadINIStr $0 "${STAMP}" "Studio" "Family"
        ReadINIStr $1 "${STAMP}" "Studio" "Mode"
        ReadINIStr $2 "${STAMP}" "Studio" "Path"
        ${If} $0 != "${FAMILY}"
        ${OrIf} $1 != $Mode
        ${OrIf} $2 != $INSTDIR
            !insertmacro StopHere "This folder belongs to a different installation. Select an empty folder."
        ${EndIf}
        StrCpy $Reinstall "1"
        Call VerifyEntries
        Return
    ${EndIf}
    FindFirst $0 $1 "$INSTDIR\*.*"
destination_next:
    StrCmp $1 "" destination_clear
    StrCmp $1 "." destination_skip
    StrCmp $1 ".." destination_skip
    FindClose $0
    !insertmacro StopHere "Choose an empty folder. Setup will not replace another application or an earlier preview."
destination_skip:
    FindNext $0 $1
    Goto destination_next
destination_clear:
    FindClose $0
FunctionEnd

!macro Sample directory item key
    SetOutPath "$INSTDIR\${directory}"
    ${If} ${FileExists} "$INSTDIR\${directory}\${item}"
        ReadINIStr $R0 "${STAMP}" "Samples" "${key}"
        GetFileTime "$INSTDIR\${directory}\${item}" $R1 $R2
    ${Else}
        StrCpy $R0 "missing"
    ${EndIf}
    ${If} $R0 == "missing"
    ${OrIf} $R0 == "$R1.$R2"
        File "${PUBLISH}\${directory}\${item}"
        GetFileTime "$INSTDIR\${directory}\${item}" $R1 $R2
        WriteINIStr "${STAMP}" "Samples" "${key}" "$R1.$R2"
    ${EndIf}
!macroend

!macro RemoveSample directory item key
    ReadINIStr $R0 "${STAMP}" "Samples" "${key}"
    GetFileTime "$INSTDIR\${directory}\${item}" $R1 $R2
    ${If} $R0 == "$R1.$R2"
        Delete "$INSTDIR\${directory}\${item}"
    ${EndIf}
!macroend

Section "${PRODUCT_NAME}"
    ; NSIS counts the ZIP itself. Reserve space for its extracted files too.
    AddSize ${TOOLCHAIN_KB}
    Call CheckDestination
    StrCpy $0 "$SYSDIR\tar.exe"
    ${If} ${FileExists} "$WINDIR\Sysnative\tar.exe"
        StrCpy $0 "$WINDIR\Sysnative\tar.exe"
    ${EndIf}
    ${IfNot} ${FileExists} "$0"
        !insertmacro StopHere "Setup needs the Windows tar.exe utility for the offline compiler."
    ${EndIf}
    InitPluginsDir
    SetOutPath "$PLUGINSDIR"
    SetCompress off
    File /oname=toolchain.zip "${TOOLCHAIN_ZIP}"
    SetCompress auto
    ClearErrors
    CreateDirectory "$INSTDIR"
    ${If} $Reinstall == "0"
        FileOpen $4 "${STAMP}" w
        IfErrors stamp_error
        FileWriteUTF16LE /BOM $4 "[Studio]$\r$\n"
        FileClose $4
    ${EndIf}
    WriteINIStr "${STAMP}" "Studio" "Family" "${FAMILY}"
    WriteINIStr "${STAMP}" "Studio" "Mode" "$Mode"
    WriteINIStr "${STAMP}" "Studio" "Path" "$INSTDIR"
    IfErrors stamp_error
    DetailPrint "Installing the offline C++ toolchain"
    nsExec::ExecToLog '"$0" -xf "$PLUGINSDIR\toolchain.zip" -C "$INSTDIR"'
    Pop $0
    Delete "$PLUGINSDIR\toolchain.zip"
    StrCmp $0 "0" 0 unpack_error
    !include "${TOOL_CHECKS}"
    !include "${PAYLOAD_LIST}"
    SetOutPath "$INSTDIR"
    ClearErrors
    WriteINIStr "${STAMP}" "Studio" "Version" "${VERSION}"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    IfErrors stamp_error
    ${If} $Mode == "Portable"
        Goto install_finished
    ${EndIf}
    WriteRegStr HKCU "${APPKEY}" "InstallDirectory" "$INSTDIR"
    WriteRegStr HKCU "${UNKEY}" "DisplayName" "${PRODUCT_NAME}"
    WriteRegStr HKCU "${UNKEY}" "Publisher" "${PUBLISHER}"
    WriteRegStr HKCU "${UNKEY}" "URLInfoAbout" "${PROJECT_URL}"
    WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\SlySdk.exe,0"
    WriteRegStr HKCU "${UNKEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNKEY}" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
    WriteRegStr HKCU "${UNKEY}" "QuietUninstallString" '$\"$INSTDIR\Uninstall.exe$\" /S'
    WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
    WriteRegDWORD HKCU "${UNKEY}" "EstimatedSize" ${SIZE_KB}
    WriteRegStr HKCU "Software\Classes\.slyn\OpenWithProgids" "${CLASS}" ""
    ReadRegStr $0 HKCU "Software\Classes\.slyn" ""
    ${If} $0 == ""
        WriteRegStr HKCU "Software\Classes\.slyn" "" "${CLASS}"
    ${EndIf}
    WriteRegStr HKCU "Software\Classes\${CLASS}" "" "SlyForge Studio project"
    WriteRegStr HKCU "Software\Classes\${CLASS}\DefaultIcon" "" '$\"$INSTDIR\SlyForge.Project.ico$\",0'
    WriteRegStr HKCU "Software\Classes\${CLASS}\shell\open\command" "" '$\"$INSTDIR\SlySdk.exe$\" $\"%1$\"'
    CreateShortcut "$SMPROGRAMS\SlyForge Studio.lnk" "$INSTDIR\SlySdk.exe"
    ${If} $AddDesktop == 1
        CreateShortcut "$DESKTOP\SlyForge Studio.lnk" "$INSTDIR\SlySdk.exe"
        WriteINIStr "${STAMP}" "Studio" "Desktop" "1"
    ${ElseIf} $HadDesktop == 1
        Delete "$DESKTOP\SlyForge Studio.lnk"
        DeleteINIStr "${STAMP}" "Studio" "Desktop"
    ${EndIf}
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
    Goto install_finished
stamp_error:
    !insertmacro StopHere "Setup cannot write the installation record. Check free space and folder permissions."
unpack_error:
    !insertmacro StopHere "Could not unpack the C++ toolchain. Close running build tools and retry Setup."
install_finished:
SectionEnd

Section "Uninstall"
    SetShellVarContext current
    Call un.VerifyRoot
    ReadINIStr $0 "${STAMP}" "Studio" "Family"
    ReadINIStr $Mode "${STAMP}" "Studio" "Mode"
    ReadINIStr $1 "${STAMP}" "Studio" "Path"
    ReadINIStr $2 "${STAMP}" "Studio" "Version"
    ${If} $0 != "${FAMILY}"
    ${OrIf} $1 != $INSTDIR
    ${OrIf} $2 != "${VERSION}"
        !insertmacro StopHere "Run the matching uninstaller from the original SlyForge Studio folder."
    ${EndIf}
    Call un.VerifyEntries
    SetOutPath "$PLUGINSDIR"
    !include "${REMOVE_LIST}"
    ReadINIStr $HadDesktop "${STAMP}" "Studio" "Desktop"
    Delete "${STAMP}"
    Delete "$INSTDIR\Uninstall.exe"
    ReadRegStr $0 HKCU "${APPKEY}" "InstallDirectory"
    ${If} $Mode == "Installed"
    ${AndIf} $0 == $INSTDIR
        Delete "$SMPROGRAMS\SlyForge Studio.lnk"
        ${If} $HadDesktop == 1
            Delete "$DESKTOP\SlyForge Studio.lnk"
        ${EndIf}
        ReadRegStr $0 HKCU "Software\Classes\.slyn" ""
        ${If} $0 == "${CLASS}"
            DeleteRegValue HKCU "Software\Classes\.slyn" ""
        ${EndIf}
        DeleteRegValue HKCU "Software\Classes\.slyn\OpenWithProgids" "${CLASS}"
        DeleteRegKey HKCU "Software\Classes\${CLASS}"
        DeleteRegValue HKCU "${APPKEY}" "InstallDirectory"
        DeleteRegKey /ifempty HKCU "${APPKEY}"
        DeleteRegKey HKCU "${UNKEY}"
        System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
    ${EndIf}
    RMDir "$INSTDIR"
SectionEnd
