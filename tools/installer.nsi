Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetFont "Segoe UI" 9
AllowSkipFiles off
SetCompressor /SOLID lzma
Name "WinAudioSink"
OutFile "..\dist\WinAudioSink-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\WinAudioSink"
BrandingText "WinAudioSink ${VERSION}"
VIProductVersion "${NUMERIC_VERSION}"
VIAddVersionKey "ProductName" "WinAudioSink"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "WinAudioSink Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 the0cp"

!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "WinVer.nsh"
!include "x64.nsh"

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\WinAudioSink"
!define RUN_KEY "Software\Microsoft\Windows\CurrentVersion\Run"
!define MUI_ICON "..\build\receiver.ico"
!define MUI_UNICON "..\build\receiver.ico"

Var launch
Page custom SetupPage SetupLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastBuild} 19041
        MessageBox MB_ICONSTOP|MB_OK "WinAudioSink requires Windows 10 version 2004 or later on a 64-bit PC." /SD IDOK
        Abort
    ${EndIf}
FunctionEnd

Function SetupPage
    !insertmacro MUI_HEADER_TEXT "Install WinAudioSink" "A lightweight Bluetooth audio receiver for Windows"
    nsDialogs::Create 1018
    Pop $0
    ${If} $0 == error
        Abort
    ${EndIf}
    ${NSD_CreateLabel} 0 6u 100% 28u "Setup will install WinAudioSink for your account and add a shortcut to the Start menu."
    Pop $0
    ${NSD_CreateLabel} 0 45u 100% 12u "Installation folder"
    Pop $0
    ${NSD_CreateText} 0 60u 100% 15u "$INSTDIR"
    Pop $0
    SendMessage $0 ${EM_SETREADONLY} 1 0
    ${NSD_CreateCheckbox} 0 96u 100% 14u "Open WinAudioSink after setup"
    Pop $launch
    ${NSD_Check} $launch
    nsDialogs::Show
FunctionEnd

Function SetupLeave
    ${NSD_GetState} $launch $launch
FunctionEnd

Section "Install"
    SetShellVarContext current
    SetRegView 64
    ClearErrors
    SetOutPath "$INSTDIR"
    File "..\dist\WinAudioSink.exe"
    File /oname=LICENSE.txt "..\LICENSE"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortcut "$SMPROGRAMS\WinAudioSink.lnk" "$INSTDIR\WinAudioSink.exe" "" "$INSTDIR\WinAudioSink.exe" 0 SW_SHOWNORMAL "" "Play Bluetooth audio from your phone on this PC"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "WinAudioSink"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "the0cp"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\WinAudioSink.exe,0"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "URLInfoAbout" "https://github.com/the0cp/WinAudioSink"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
    SectionGetSize 0 $0
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" $0
    ${If} ${Errors}
        MessageBox MB_ICONSTOP|MB_OK "Setup could not finish installing WinAudioSink. Check your account permissions and try again." /SD IDOK
        SetErrorLevel 1
        Abort
    ${EndIf}
    SetAutoClose true
SectionEnd

Function .onInstSuccess
    ${IfNot} ${Silent}
    ${AndIf} $launch == ${BST_CHECKED}
        Exec '"$INSTDIR\WinAudioSink.exe"'
    ${EndIf}
FunctionEnd

Section "Uninstall"
    SetShellVarContext current
    SetRegView 64
    retry:
    ClearErrors
    Delete "$INSTDIR\WinAudioSink.exe"
    ${If} ${Errors}
        MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Exit WinAudioSink from the system tray and click Retry." /SD IDCANCEL IDRETRY retry
        SetErrorLevel 1
        Abort
    ${EndIf}

    ; A portable copy can own the same sign-in setting.
    ReadRegStr $0 HKCU "${RUN_KEY}" "BluetoothReceiver"
    ${If} $0 == '"$INSTDIR\WinAudioSink.exe" --background'
        DeleteRegValue HKCU "${RUN_KEY}" "BluetoothReceiver"
    ${EndIf}
    Delete "$SMPROGRAMS\WinAudioSink.lnk"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
