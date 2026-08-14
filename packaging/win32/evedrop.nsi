; evedrop Windows 11 installer (NSIS 3)
; Build: makensis -DEVEDROP_BIN=path\to\evedrop.exe -DEVEDROP_DIST=path\to\dlls evedrop.nsi

!ifndef EVEDROP_BIN
  !define EVEDROP_BIN "..\..\src\evedrop.exe"
!endif
!ifndef EVEDROP_DIST
  !define EVEDROP_DIST "."
!endif
!ifndef EVEDROP_OUT
  !define EVEDROP_OUT "evedrop-setup.exe"
!endif

Unicode true
RequestExecutionLevel admin

!define APPNAME "evedrop"
!define APPVER "0.1.0"
!define PUBLISHER "coldcanuk"
!define URL "https://github.com/coldcanuk/evedrop"

Name "${APPNAME} ${APPVER}"
OutFile "${EVEDROP_OUT}"
InstallDir "$PROGRAMFILES64\${APPNAME}"
InstallDirRegKey HKLM "Software\${APPNAME}" "InstallDir"

Page directory
Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

Section "Install"
  SetOutPath "$INSTDIR"
  File "${EVEDROP_BIN}"
  File /nonfatal "${EVEDROP_DIST}\*.dll"
  File /nonfatal /r "${EVEDROP_DIST}\lib"
  File /nonfatal /r "${EVEDROP_DIST}\share"

  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortCut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\evedrop.exe"
  CreateShortCut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\evedrop.exe"

  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "Software\${APPNAME}" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
      "DisplayName" "${APPNAME}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
      "DisplayVersion" "${APPVER}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
      "Publisher" "${PUBLISHER}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
      "URLInfoAbout" "${URL}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}" \
      "UninstallString" "$INSTDIR\uninstall.exe"
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\evedrop.exe"
  Delete "$INSTDIR\uninstall.exe"
  Delete "$INSTDIR\*.dll"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\share"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk"
  RMDir "$SMPROGRAMS\${APPNAME}"
  Delete "$DESKTOP\${APPNAME}.lnk"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPNAME}"
  DeleteRegKey HKLM "Software\${APPNAME}"
SectionEnd
