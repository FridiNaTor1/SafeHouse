Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"

Name "${PRODUCT_NAME}"
OutFile "${OUTFILE}"
VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey "FileDescription" "${PRODUCT_NAME} Setup"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${FILE_VERSION}"
InstallDir "$LOCALAPPDATA\Programs\Sly SDK"
InstallDirRegKey HKCU "Software\SlySDK" "InstallDirectory"
RequestExecutionLevel user
SetCompressor zlib

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "${PRODUCT_NAME}"
    SetOutPath "$INSTDIR"
    File /r "${PUBLISH}\*.*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "Software\SlySDK" "InstallDirectory" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SlySDK" "DisplayName" "${PRODUCT_NAME}"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SlySDK" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SlySDK" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
    WriteRegStr HKCU "Software\Classes\.slyn\OpenWithProgids" "SlySDK.Project" ""
    ReadRegStr $0 HKCU "Software\Classes\.slyn" ""
    ${If} $0 == ""
        WriteRegStr HKCU "Software\Classes\.slyn" "" "SlySDK.Project"
    ${EndIf}
    WriteRegStr HKCU "Software\Classes\SlySDK.Project" "" "SlyForge project"
    WriteRegStr HKCU "Software\Classes\SlySDK.Project\DefaultIcon" "" '$\"$INSTDIR\SlyForge.Project.ico$\",0'
    WriteRegStr HKCU "Software\Classes\SlySDK.Project\shell\open\command" "" '$\"$INSTDIR\SlySdk.exe$\" $\"%1$\"'
    CreateShortcut "$SMPROGRAMS\Sly SDK.lnk" "$INSTDIR\SlySdk.exe"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

Section "Uninstall"
    !include "${REMOVE_LIST}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    Delete "$SMPROGRAMS\Sly SDK.lnk"
    ReadRegStr $0 HKCU "Software\Classes\.slyn" ""
    ${If} $0 == "SlySDK.Project"
        DeleteRegValue HKCU "Software\Classes\.slyn" ""
    ${EndIf}
    DeleteRegValue HKCU "Software\Classes\.slyn\OpenWithProgids" "SlySDK.Project"
    DeleteRegKey HKCU "Software\Classes\SlySDK.Project"
    DeleteRegKey HKCU "Software\SlySDK"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SlySDK"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
