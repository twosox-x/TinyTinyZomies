; Tiny Tiny Zombies - Windows installer (NSIS 3, buildable on Linux: tools/installer/make_installer_windows.sh)
;   makensis -DSTAGE=<dist/TinyTinyZombies-windows> -DOUTFILE=<dist/TinyTinyZombies-Setup.exe> -DVERSION=0.1.0 windows.nsi
; Per-user install: %LOCALAPPDATA%\TinyTinyZombies, no administrator rights / UAC prompt. Start Menu + Desktop shortcuts,
; an uninstaller (Settings > Apps), "Run Tiny Tiny Zombies" on the finish page. The installer is NOT code-signed.
; Saved settings live in %APPDATA%\TinyTinyZombies (the game's own folder) and are kept on uninstall.
Unicode true
!include "MUI2.nsh"
!ifndef VERSION
  !define VERSION "0.1.0"
!endif
!ifndef STAGE
  !error "pass -DSTAGE=<packaged windows folder>"
!endif
!ifndef ICON
  !error "pass -DICON=<ttz.ico>"
!endif
!ifndef OUTFILE
  !define OUTFILE "TinyTinyZombies-Setup.exe"
!endif
!define APP "Tiny Tiny Zombies"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\TinyTinyZombies"

Name "${APP}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\TinyTinyZombies"
InstallDirRegKey HKCU "Software\TinyTinyZombies" "InstallDir"
RequestExecutionLevel user
SetCompressor lzma          ; non-solid: data.pak is already zstd-compressed and is stored as is (SetCompress auto)
BrandingText "${APP} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "twosox"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "This will install ${APP} ${VERSION} for your Windows account only (no administrator rights needed).$\r$\n$\r$\nThis installer is not code-signed. If Windows SmartScreen showed $\"Windows protected your PC$\", you already chose More info > Run anyway; the game itself may show the same prompt the first time it starts.$\r$\n$\r$\nClick Next to continue."
!define MUI_FINISHPAGE_RUN "$INSTDIR\ttz.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Run ${APP}"
!define MUI_FINISHPAGE_TEXT "${APP} is installed. Start it from the Start Menu or the Desktop shortcut.$\r$\n$\r$\nThe game is not code-signed: if Windows SmartScreen says $\"Windows protected your PC$\" when it starts, click More info, then Run anyway. You only need to do this once."

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\EULA.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Install"
  SetShellVarContext current
  SetOutPath "$INSTDIR"
  File "${STAGE}\ttz.exe"
  File "${STAGE}\data.pak"
  File "${STAGE}\README.txt"
  File "${STAGE}\EULA.txt"
  File "${STAGE}\AI_AGENTS_READ_THIS.txt"
  File "${STAGE}\AGENTS.md"
  File "${STAGE}\CLAUDE.md"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\${APP}"
  CreateShortcut "$SMPROGRAMS\${APP}\${APP}.lnk" "$INSTDIR\ttz.exe" "" "$INSTDIR\ttz.exe" 0
  CreateShortcut "$SMPROGRAMS\${APP}\Uninstall ${APP}.lnk" "$INSTDIR\Uninstall.exe"
  CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\ttz.exe" "" "$INSTDIR\ttz.exe" 0
  WriteRegStr HKCU "Software\TinyTinyZombies" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "twosox"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\ttz.exe,0"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  Delete "$DESKTOP\${APP}.lnk"
  Delete "$SMPROGRAMS\${APP}\${APP}.lnk"
  Delete "$SMPROGRAMS\${APP}\Uninstall ${APP}.lnk"
  RMDir "$SMPROGRAMS\${APP}"
  Delete "$INSTDIR\ttz.exe"
  Delete "$INSTDIR\data.pak"
  Delete "$INSTDIR\README.txt"
  Delete "$INSTDIR\EULA.txt"
  Delete "$INSTDIR\AI_AGENTS_READ_THIS.txt"
  Delete "$INSTDIR\AGENTS.md"
  Delete "$INSTDIR\CLAUDE.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKCU "Software\TinyTinyZombies"
SectionEnd
