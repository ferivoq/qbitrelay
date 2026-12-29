; qBitRelay desktop preview. Keep stock qBittorrent's registry and profiles intact.
; SPDX-License-Identifier: GPL-2.0-or-later
Unicode true
RequestExecutionLevel user
Name "qBitRelay"
OutFile "qbitrelay_setup.exe"
InstallDir "$LOCALAPPDATA\Programs\qBitRelay"
Icon "..\..\src\icons\qbitrelay.ico"
UninstallIcon "..\..\src\icons\qbitrelay.ico"
SetCompressor /SOLID lzma
!define UninstallKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\io.github.ferivoq.qBitRelay"

Page instfiles
UninstPage uninstConfirm
UninstPage instfiles

; Use the same explicit file list for install and uninstall. Never recursively
; remove the installation directory, which can contain user-created files.
!macro CopyFile DIR NAME
    SetOutPath "$INSTDIR${DIR}"
    File "${QBT_DIST_DIR}${DIR}\${NAME}"
!macroend

!macro RemoveFile DIR NAME
    Delete "$INSTDIR${DIR}\${NAME}"
!macroend

!macro Payload OP
    !insertmacro ${OP} "" "qbitrelay.exe"
    !insertmacro ${OP} "" "qt.conf"
    !insertmacro ${OP} "" "AUTHORS"
    !insertmacro ${OP} "" "COPYING"
    !insertmacro ${OP} "" "COPYING.GPLv2"
    !insertmacro ${OP} "" "COPYING.GPLv3"
    !insertmacro ${OP} "" "Qt6Core.dll"
    !insertmacro ${OP} "" "Qt6Gui.dll"
    !insertmacro ${OP} "" "Qt6Network.dll"
    !insertmacro ${OP} "" "Qt6Sql.dll"
    !insertmacro ${OP} "" "Qt6Svg.dll"
    !insertmacro ${OP} "" "Qt6Widgets.dll"
    !insertmacro ${OP} "" "Qt6Xml.dll"
    !insertmacro ${OP} "\plugins\iconengines" "qsvgicon.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qgif.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qicns.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qico.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qjpeg.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qsvg.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qtga.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qtiff.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qwbmp.dll"
    !insertmacro ${OP} "\plugins\imageformats" "qwebp.dll"
    !insertmacro ${OP} "\plugins\platforms" "qwindows.dll"
    !insertmacro ${OP} "\plugins\sqldrivers" "qsqlite.dll"
    !insertmacro ${OP} "\plugins\styles" "qmodernwindowsstyle.dll"
    !insertmacro ${OP} "\plugins\tls" "qschannelbackend.dll"
!macroend

Section
    !insertmacro Payload CopyFile
    SetOutPath "$INSTDIR"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortcut "$SMPROGRAMS\qBitRelay.lnk" "$INSTDIR\qbitrelay.exe"
    WriteRegStr HKCU "${UninstallKey}" "DisplayName" "qBitRelay"
    WriteRegStr HKCU "${UninstallKey}" "DisplayIcon" "$INSTDIR\qbitrelay.exe"
    WriteRegStr HKCU "${UninstallKey}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UninstallKey}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
SectionEnd

Section "Uninstall"
    !insertmacro Payload RemoveFile
    RMDir "$INSTDIR\plugins\iconengines"
    RMDir "$INSTDIR\plugins\imageformats"
    RMDir "$INSTDIR\plugins\platforms"
    RMDir "$INSTDIR\plugins\sqldrivers"
    RMDir "$INSTDIR\plugins\styles"
    RMDir "$INSTDIR\plugins\tls"
    RMDir "$INSTDIR\plugins"
    Delete "$SMPROGRAMS\qBitRelay.lnk"
    DeleteRegKey HKCU "${UninstallKey}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
