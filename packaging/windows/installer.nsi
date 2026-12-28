; SPDX-FileCopyrightText: 2026 OkularInk
; SPDX-License-Identifier: GPL-2.0-or-later
;
; Installer for the folder made by collect.sh. For the current user only, no admin rights needed.
;   makensis -DSOURCE=<folder> -DARCH=<arm64|x86_64> -DVERSION=<text> -DOUT=<setup.exe> installer.nsi
; "setup.exe /S" installs without questions.
Unicode true
!include MUI2.nsh
!include x64.nsh
!include LogicLib.nsh

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\OkularInk"
Name "OkularInk"
OutFile "${OUT}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
InstallDir "$LOCALAPPDATA\Programs\OkularInk"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
BrandingText "OkularInk ${VERSION}, an unofficial fork of Okular"

!define MUI_ICON "${ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\okularink.exe"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"
!insertmacro MUI_LANGUAGE "Spanish"

; A program that is running cannot be replaced: its file cannot be opened for writing
!macro StopIfRunning
    ${If} ${FileExists} "$INSTDIR\bin\okularink.exe"
        ClearErrors
        FileOpen $0 "$INSTDIR\bin\okularink.exe" a
        ${If} ${Errors}
            MessageBox MB_OK|MB_ICONEXCLAMATION "OkularInk is open. Please save your work, close it and start again." /SD IDOK
            SetErrorLevel 2
            Abort
        ${EndIf}
        FileClose $0
    ${EndIf}
!macroend

; Only what the installer has put there, never the whole folder: it may hold other files
!macro RemoveProgram
    RMDir /r "$INSTDIR\bin"
    RMDir /r "$INSTDIR\etc"
    RMDir /r "$INSTDIR\licenses"
    RMDir /r "$INSTDIR\share"
    Delete "$INSTDIR\register.ps1"
!macroend

Function .onInit
!if "${ARCH}" == "arm64"
    ${IfNot} ${IsNativeARM64}
        MessageBox MB_OK|MB_ICONSTOP "This is the version for ARM64 processors. Please use the x86_64 installer on this PC." /SD IDOK
        SetErrorLevel 3
        Abort
    ${EndIf}
!else
    ${IfNot} ${RunningX64}
        MessageBox MB_OK|MB_ICONSTOP "OkularInk needs a 64-bit Windows." /SD IDOK
        SetErrorLevel 3
        Abort
    ${EndIf}
!endif
FunctionEnd

Section
    !insertmacro StopIfRunning
    ${If} ${FileExists} "$INSTDIR\Uninstall.exe"
    ${AndIf} ${FileExists} "$INSTDIR\bin\okularink.exe"
        !insertmacro RemoveProgram ; an older OkularInk
    ${ElseIf} ${FileExists} "$INSTDIR\bin\*.*"
        MessageBox MB_OK|MB_ICONSTOP "There is already a folder $\"bin$\" in $INSTDIR. Please choose another folder." /SD IDOK
        SetErrorLevel 4
        Abort
    ${EndIf}
    SetOutPath "$INSTDIR"
    File /r "${SOURCE}/*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKCU "${KEY}" "DisplayName" "OkularInk"
    WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\bin\okularink.exe,0"
    WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
    ; Start menu and "Open with"
    nsExec::ExecToLog 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$INSTDIR\register.ps1"'
    Pop $0
    ${If} $0 != 0
        MessageBox MB_OK|MB_ICONEXCLAMATION "OkularInk is installed, but could not be added to the Start menu. You can start $INSTDIR\bin\okularink.exe directly." /SD IDOK
        SetErrorLevel 5
    ${EndIf}
SectionEnd

Section Uninstall
    ${IfNot} ${FileExists} "$INSTDIR\bin\okularink.exe"
        MessageBox MB_OK|MB_ICONSTOP "OkularInk was not found in $INSTDIR, nothing is removed." /SD IDOK
        SetErrorLevel 6
        Abort
    ${EndIf}
    !insertmacro StopIfRunning
    nsExec::ExecToLog 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$INSTDIR\register.ps1" -Uninstall'
    Pop $0
    !insertmacro RemoveProgram
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${KEY}"
SectionEnd
