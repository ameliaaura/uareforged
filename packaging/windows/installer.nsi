; UA Reforged - Windows installer (NSIS 3, built by packaging/windows/build-windows.sh).
; Per-user install: no administrator prompt, default %LOCALAPPDATA%\Programs\UA Reforged.
; It installs the engine and its launcher only: NO game files. On first start the app asks for the player's own
; Urban Assault folder or fetches the community package from the Metropolis Dawn community (see README-Windows.txt).
; Defines passed in by the build script: STAGE, GEN, OUTFILE, VERSION, ICON, EST_KB.

Unicode true
ManifestDPIAware true
RequestExecutionLevel user
SetCompressor /SOLID lzma

!define APPNAME "UA Reforged"
!define STUB "UA Reforged.exe"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\UAReforged"
!define DATADIR "$LOCALAPPDATA\UA Reforged"
; join links (uareforged://join/<code>, from the site's join page) for this user only; the starter checks the link
; (stub/join_arg.h) and the game checks it again (src/join_link.h)
!define LINKKEY "Software\Classes\uareforged"
!define LINKCMD '"$INSTDIR\${STUB}" -joinlink "%1"'
; Windows Firewall for co-op hosting (launcher\firewall.ps1): the player's choice on the "Playing together" page; the
; rule itself needs one Windows permission prompt (UAC). Unticked or declined: nothing changes, the install goes on.
!define PS '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass'
!define ENGINE "$INSTDIR\engine\UA-Reforged-engine.exe"

Name "${APPNAME}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\${APPNAME}"
InstallDirRegKey HKCU "${UNINSTKEY}" "InstallLocation"
BrandingText "${APPNAME} ${VERSION}"
ShowInstDetails nevershow
ShowUninstDetails nevershow
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APPNAME}"
VIAddVersionKey "FileDescription" "${APPNAME} installer"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Engine: GPL-2.0 (OpenUA / UA_source)"
VIAddVersionKey "CompanyName" "Amelia Aura"
VIAddVersionKey "InternalName" "UA-Reforged-Setup"
VIAddVersionKey "OriginalFilename" "UA-Reforged-${VERSION}-Windows-Setup.exe"
VIAddVersionKey "Comments" "Installer for UA Reforged, an open-source game engine (GNU GPL version 2). Source: https://github.com/ameliaaura/uareforged"

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "nsDialogs.nsh"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "This installs ${APPNAME} ${VERSION} for your Windows account only (no administrator rights needed).$\r$\n$\r$\n${APPNAME} is the 1998 game Urban Assault on the open-source OpenUA engine, with modern graphics. Unofficial, free, non-commercial fan project.$\r$\n$\r$\nIt contains no game files. Free. No CD needed: the app gets the game files for you. On first start one step sets everything up (the game from the Metropolis Dawn fan community's server, and the new look), or uses your own Urban Assault folder."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APPNAME} now"
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchGame
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\README-Windows.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Show the read-me"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

!insertmacro MUI_PAGE_WELCOME
Page custom FirewallPage FirewallLeave
; no components page: the desktop shortcut is always made on a new install (the uninstaller removes it); an update
; keeps the desktop as the player left it (SecDesktop)
; no folder page and no file list: both would show the player's account folder (it shows when they stream or share
; a screenshot). It always installs to the per-user Programs folder; the zip is there for any other place.
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!include "${GEN}\uninstall-list.nsh"

; a silent run (the launcher's one-click update: "Setup.exe /S /D=<the install folder>") over an existing install keeps
; the desktop as the player left it (no desktop shortcut comes back after they removed it)
Var WASINSTALLED
Function .onInit
  ReadRegStr $WASINSTALLED HKCU "${UNINSTKEY}" "InstallLocation"
FunctionEnd

; "Playing together": one tick box, ticked; the page is left out when the rule is already there
Var FWBOX
Var FWWANT
Function FirewallPage
  StrCpy $FWWANT 0
  ${If} ${FileExists} "$INSTDIR\launcher\firewall.ps1"
    nsExec::ExecToStack '${PS} -File "$INSTDIR\launcher\firewall.ps1" check "${ENGINE}"'
    Pop $0
    Pop $1
    StrCpy $1 $1 7
    ${If} $1 == "allowed"
      Abort
    ${EndIf}
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "Playing together" "Co-op games with friends"
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateLabel} 0 0 100% 36u "You can host co-op games and your friends join them over the internet or your home network. For that, Windows Firewall must let UA Reforged receive their game traffic."
  Pop $0
  ${NSD_CreateCheckbox} 0 44u 100% 12u "Let friends join games I host. Windows will ask for permission once."
  Pop $FWBOX
  ${NSD_Check} $FWBOX
  ${NSD_CreateLabel} 0 62u 100% 48u "This adds one rule for UA Reforged's game file only, and only for the kind of traffic the game uses (UDP), on home and public networks. Nothing else changes. Untick it, or say No when Windows asks, and the game still installs; friends may then not be able to join games you host. Uninstalling UA Reforged removes the rule."
  Pop $0
  nsDialogs::Show
FunctionEnd

Function FirewallLeave
  ${NSD_GetState} $FWBOX $FWWANT
FunctionEnd

Function LaunchGame
  SetOutPath "$INSTDIR"
  Exec '"$INSTDIR\${STUB}"'
FunctionEnd

Section "${APPNAME} (required)" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File /r "${STAGE}\*"

  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  SetOutPath "$INSTDIR"
  CreateShortCut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\${STUB}" "" "$INSTDIR\${STUB}" 0
  CreateShortCut "$SMPROGRAMS\${APPNAME}\Install UA Reforged VR on my Quest.lnk" "$INSTDIR\${STUB}" "-UaQuest" "$INSTDIR\${STUB}" 0
  CreateShortCut "$SMPROGRAMS\${APPNAME}\${APPNAME} - Read me.lnk" "$INSTDIR\README-Windows.txt"
  CreateShortCut "$SMPROGRAMS\${APPNAME}\Uninstall ${APPNAME}.lnk" "$INSTDIR\Uninstall.exe"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTKEY}" "Publisher" "UA Reforged (OpenUA community engine)"
  WriteRegStr HKCU "${UNINSTKEY}" "URLInfoAbout" "https://uareforged.pages.dev/"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\${STUB}"
  WriteRegStr HKCU "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "EstimatedSize" ${EST_KB}

  WriteRegStr HKCU "${LINKKEY}" "" "URL:UA Reforged join link"
  WriteRegStr HKCU "${LINKKEY}" "URL Protocol" ""
  WriteRegStr HKCU "${LINKKEY}\DefaultIcon" "" '"$INSTDIR\${STUB}",0'
  WriteRegStr HKCU "${LINKKEY}\shell\open\command" "" '${LINKCMD}'

  ; the firewall rule the player asked for on "Playing together" (never in a silent run)
  ${IfNot} ${Silent}
  ${AndIf} $FWWANT == ${BST_CHECKED}
    ClearErrors
    ExecShellWait "runas" "$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "$INSTDIR\launcher\firewall.ps1" add "${ENGINE}"' SW_HIDE
    nsExec::ExecToStack '${PS} -File "$INSTDIR\launcher\firewall.ps1" check "${ENGINE}"'
    Pop $0
    Pop $1
    StrCpy $1 $1 7
    ${If} $1 != "allowed"
      MessageBox MB_OK|MB_ICONINFORMATION "Windows did not add the permission, so friends may not be able to join games you host. UA Reforged is installed and works as usual. To add it later, see How to play together on the UA Reforged website."
    ${EndIf}
  ${EndIf}
SectionEnd

; the desktop shortcut: made by every install the player runs; a silent update over an existing install makes it only
; when it is still there (no shortcut comes back after the player removed it)
Section "Desktop shortcut" SecDesktop
  ${IfNot} ${Silent}
  ${OrIf} $WASINSTALLED == ""
  ${OrIf} ${FileExists} "$DESKTOP\${APPNAME}.lnk"
    SetOutPath "$INSTDIR"
    CreateShortCut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\${STUB}" "" "$INSTDIR\${STUB}" 0
  ${EndIf}
SectionEnd

; Uninstall: the program files and shortcuts. Your saved games, the downloaded game and the Reforge pack in
; %LOCALAPPDATA%\UA Reforged stay unless you say so (silent: "Uninstall.exe /S /PURGE" removes them too).
; Your own Urban Assault folder is never touched: the app only links to it, and the links are removed as links.
Section "Uninstall"
  StrCpy $0 "keep"
  ${GetParameters} $1
  ClearErrors
  ${GetOptions} $1 "/PURGE" $2
  ${IfNot} ${Errors}
    StrCpy $0 "purge"
  ${ElseIf} ${FileExists} "${DATADIR}\*.*"
    MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "Also delete your UA Reforged saved games and settings, the downloaded game and the Reforge pack (UA Reforged's own data folder)?$\r$\n$\r$\nYour own Urban Assault folder is not touched." /SD IDNO IDNO keepdata
    StrCpy $0 "purge"
    keepdata:
  ${EndIf}
  ${If} $0 == "purge"
  ${AndIf} ${FileExists} "$INSTDIR\launcher\UA-Reforged.ps1"
    ; the launcher removes its folder junction-safe (links are unlinked, never followed)
    nsExec::Exec '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$INSTDIR\launcher\UA-Reforged.ps1" -UaPurge'
    Pop $3
  ${EndIf}

  ; our firewall rule (one Windows permission prompt; not in a silent run). Declined: the rule stays and does nothing
  ; (its game file is gone); Windows Security > Firewall > Advanced settings lists it as "UA Reforged co-op hosting".
  ${IfNot} ${Silent}
  ${AndIf} ${FileExists} "$INSTDIR\launcher\firewall.ps1"
    nsExec::ExecToStack '${PS} -File "$INSTDIR\launcher\firewall.ps1" ours "${ENGINE}"'
    Pop $0
    Pop $1
    StrCpy $1 $1 3
    ${If} $1 == "yes"
      ExecShellWait "runas" "$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "$INSTDIR\launcher\firewall.ps1" remove' SW_HIDE
    ${EndIf}
  ${EndIf}

  Delete "$DESKTOP\${APPNAME}.lnk"
  RMDir /r "$SMPROGRAMS\${APPNAME}"
  DeleteRegKey HKCU "${UNINSTKEY}"
  ; the join link registration, only while it is still this install's
  ReadRegStr $4 HKCU "${LINKKEY}\shell\open\command" ""
  ${If} $4 == '${LINKCMD}'
    DeleteRegKey HKCU "${LINKKEY}"
  ${EndIf}
  ; only the named items the installer put down (generated list), never a blind delete of the folder
  !insertmacro UA_UNINSTALL_LIST
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
