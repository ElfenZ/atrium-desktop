Unicode true

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "StrFunc.nsh"
!include "WinVer.nsh"
!include "x64.nsh"
${StrLoc}

!define PRODUCT_VERSION "3.4.0"
; makensis resolves these paths from the script's directory by default (do not use /NOCD).
!ifdef UPGRADE_TEST_ROOT
  !define PAYLOAD "${UPGRADE_TEST_ROOT}\payload"
  !define SETUP_OUTPUT "${UPGRADE_TEST_ROOT}\setup-test.exe"
  !define UPGRADE_LOG_DIR "${UPGRADE_TEST_ROOT}"
!else
  !define PAYLOAD "..\..\atrium-sync-340\dist\Atrium"
  !define UPGRADE_LOG_DIR "$TEMP"
!endif
!ifdef UPGRADE_TEST_NO_POWERSHELL
  !ifndef UPGRADE_TEST_ROOT
    !error "The missing PowerShell fixture requires UPGRADE_TEST_ROOT."
  !endif
  !define UPGRADE_POWERSHELL "${UPGRADE_TEST_ROOT}\missing-powershell.exe"
!else
  !define UPGRADE_POWERSHELL "$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
!endif
!if /FileExists "${PAYLOAD}\development.txt"
  !error "The setup requires a Release distribution without development.txt."
!endif

Name "Atrium ${PRODUCT_VERSION}"
!ifndef SETUP_OUTPUT
  !define SETUP_OUTPUT "..\..\atrium-sync-340\dist\Atrium-${PRODUCT_VERSION}-Setup-Upgrade-win-x64.exe"
!endif
OutFile "${SETUP_OUTPUT}"
!ifdef UPGRADE_TEST_ROOT
  SilentInstall silent
  InstallDir "${UPGRADE_TEST_ROOT}\installed"
!else
  InstallDir "$LOCALAPPDATA\Programs\Atrium\"
  InstallDirRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Atrium" "InstallLocation"
!endif
RequestExecutionLevel user
ManifestSupportedOS all
CRCCheck force
SetCompressor /SOLID lzma
AllowSkipFiles off
BrandingText "Atrium ${PRODUCT_VERSION} · x64"

VIProductVersion "${PRODUCT_VERSION}.0"
VIAddVersionKey /LANG=2052 "ProductName" "Atrium"
VIAddVersionKey /LANG=2052 "FileDescription" "Atrium 安装程序"
VIAddVersionKey /LANG=2052 "FileVersion" "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=2052 "ProductVersion" "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=2052 "LegalCopyright" "Atrium contributors"

!ifndef UPGRADE_TEST_ROOT
  !define MUI_ICON "..\..\atrium-sync-340\assets\atrium.ico"
!endif
!define MUI_ABORTWARNING
!define MUI_ABORTWARNING_CANCEL_DEFAULT
!define MUI_CUSTOMFUNCTION_ABORT DiscardStage
!define MUI_DIRECTORYPAGE_TEXT_TOP "选择已有的 Atrium 安装目录进行原位升级，或选择本机磁盘上的新文件夹或空文件夹。"
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckDirectoryPage
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Atrium 安装完成"
!define MUI_FINISHPAGE_TEXT "双击安装目录中的 Atrium.exe 启动。首次启动后，可从开始菜单打开 Atrium。$\r$\n$\r$\n卸载：首次启动后，在 Windows 设置的“应用”中找到 Atrium，选择“卸载”。$\r$\n$\r$\n若尚未启动，可在安装目录打开终端，运行 .\Atrium.exe --uninstall。"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "SimpChinese"

Var InstallError
Var InstallParent
Var TargetExists
Var StageDir
Var UpgradeTarget
Var ConfirmedUpgradePath

!include "upgrade-launch.nsh"

Function .onInit
  ${IfNot} ${RunningX64}
  ${OrIfNot} ${AtLeastBuild} 19041
    MessageBox MB_OK|MB_ICONSTOP "此安装包需要 64 位 Windows 10（版本 2004）或更高版本。" /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}
!ifdef UPGRADE_TEST_ROOT
  ; No test build may select an installation outside its compiled fixture.
  StrCmp $INSTDIR "${UPGRADE_TEST_ROOT}\installed" +3
  SetErrorLevel 1
  Abort
  StrCpy $ConfirmedUpgradePath $INSTDIR
!endif
FunctionEnd

Function CheckDirectoryPage
  StrCpy $ConfirmedUpgradePath ""
  Call ValidateTarget
  StrCmp $InstallError "" checked
  MessageBox MB_OK|MB_ICONEXCLAMATION "$InstallError" /SD IDOK
  Abort
checked:
  StrCmp $UpgradeTarget 0 done
  MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "检测到已有的 Atrium：$\r$\n$INSTDIR$\r$\n$\r$\n确认原位升级？安装器会保留旧程序和数据的备份；无法安全退出旧版时会中止。" /SD IDNO IDYES confirmed
  Abort
confirmed:
  StrCpy $ConfirmedUpgradePath $INSTDIR
done:
FunctionEnd

Function ValidateTarget
  StrCpy $InstallError "请选择本机磁盘上的普通文件夹，不要使用磁盘根目录、链接或系统目录。"
  StrCpy $TargetExists 0
  StrCpy $UpgradeTarget 0

  ; Accept an absolute DOS path only. Reject normalization that would change its meaning.
  StrCpy $0 $INSTDIR 2 1
  StrCmp $0 ":\" 0 done
  StrCpy $0 $INSTDIR 3
  System::Call 'kernel32::GetDriveTypeW(w r0) i.r1'
  IntCmp $1 3 fixed_disk done done
fixed_disk:
  ; A fixed-drive letter can still be a SUBST alias for a protected directory.
  StrCpy $6 $0 2
  System::Call 'kernel32::QueryDosDeviceW(w r6, w .r1, i ${NSIS_MAX_STRLEN}) i.r2'
  IntCmp $2 0 done
  StrCpy $1 $1 8
  StrCmp $1 "\Device\" 0 done
  StrCpy $1 $INSTDIR 1 -1
  StrCmp $1 "\" 0 full_path
  StrCpy $INSTDIR $INSTDIR -1
full_path:
  StrLen $1 $INSTDIR
  IntCmp $1 3 done done +1
  System::Call 'kernel32::GetFullPathNameW(w "$INSTDIR", i ${NSIS_MAX_STRLEN}, w .r1, p 0) i.r2'
  IntCmp $2 0 done
  IntCmp $2 ${NSIS_MAX_STRLEN} done +1 done
  StrCmp $1 $INSTDIR 0 done

  StrCpy $1 $INSTDIR "" 3
  StrCpy $2 ':<>$\"|?*/'
  StrCpy $3 0
check_chars:
  StrCpy $4 $2 1 $3
  StrCmp $4 "" ancestors
  ${StrLoc} $5 $1 $4 ">"
  StrCmp $5 "" 0 done
  IntOp $3 $3 + 1
  Goto check_chars

ancestors:
  ReadEnvStr $5 "ProgramData"
  ${GetParent} "$INSTDIR" $InstallParent
  StrCpy $InstallParent "$InstallParent\"
  ; GetParent returns C: for a folder directly under C:\.
  StrCpy $1 $INSTDIR
check_ancestor:
  StrCmp $1 $6 ready
  StrCpy $2 $1 1 -1
  StrCmp $2 "." done
  StrCmp $2 " " done
  System::Call 'kernel32::GetFileAttributesW(w r1) i.r2 ?e'
  Pop $3
  IntCmp $2 -1 missing
  IntOp $3 $2 & 0x410
  IntCmp $3 0x10 directory done done ; directory, without the reparse-point flag
missing:
  IntCmp $3 2 directory
  IntCmp $3 3 directory done done

directory:
  ; Expand 8.3 aliases on existing paths before checking protected locations.
  StrCpy $4 $1
  IntCmp $2 -1 protected
  System::Call 'kernel32::GetLongPathNameW(w r1, w .r4, i ${NSIS_MAX_STRLEN}) i.r3'
  IntCmp $3 0 done
  IntCmp $3 ${NSIS_MAX_STRLEN} done +1 done
protected:
  StrCmp $4 $WINDIR done
  StrCmp $4 $PROGRAMFILES32 done
  StrCmp $4 $PROGRAMFILES64 done
  StrCmp $4 $5 done
!ifndef UPGRADE_TEST_ROOT
  StrCmp $4 "$LOCALAPPDATA\Atrium" done
!endif
  StrCmp $4 $TEMP done
  StrCmp $4 "$0$$RECYCLE.BIN" done
  StrCmp $4 "$0System Volume Information" done
  StrCmp $1 $INSTDIR 0 next_ancestor
  IntCmp $2 -1 next_ancestor
  StrCpy $TargetExists 1
next_ancestor:
  ${GetParent} "$1" $1
  Goto check_ancestor

ready:
  StrCmp $TargetExists 0 valid
  System::Call 'shlwapi::PathIsDirectoryEmptyW(w "$INSTDIR") i.r0'
  IntCmp $0 0 not_empty
valid:
  StrCpy $InstallError ""
  Goto done
not_empty:
  StrCpy $InstallError "所选文件夹非空，且无法识别为已有的 Atrium 安装。请选择已有的 Atrium 安装目录、新文件夹或空文件夹。"
  ; The upgrade helper verifies the manifest and binary again before making changes.
  IfFileExists "$INSTDIR\Atrium.exe" 0 done
  IfFileExists "$INSTDIR\package-manifest.json" 0 done
  StrCpy $UpgradeTarget 1
  StrCpy $InstallError ""
done:
FunctionEnd

Function DiscardStage
  StrCmp $StageDir "" done
  SetOutPath "$TEMP"
  ; Do not recurse into a reparse point if the staging path was replaced.
  System::Call 'kernel32::GetFileAttributesW(w "$StageDir") i.r0'
  IntOp $0 $0 & 0x410
  IntCmp $0 0x10 0 done done
  RMDir /r "$StageDir"
  StrCpy $StageDir ""
done:
FunctionEnd

Function .onInstFailed
  Call DiscardStage
  SetErrorLevel 1
FunctionEnd

Section "Atrium"
  Call ValidateTarget
  StrCmp $InstallError "" 0 failed
  StrCmp $UpgradeTarget 0 prepare
  StrCmp $ConfirmedUpgradePath $INSTDIR prepare
  StrCpy $InstallError "未确认原位升级。请在安装向导中选择旧版目录并确认。"
  Goto failed
prepare:
  StrCmp $UpgradeTarget 0 +3
  Call OpenUpgradeLog
  StrCmp $InstallError "" 0 failed
  StrCpy $InstallError "无法在所选位置写入。请选择有写入权限的文件夹后重试。"
  ClearErrors
  CreateDirectory "$InstallParent"
  IfErrors failed

  ; Extract beside the destination; publish only by a same-volume, no-replace rename.
  System::Call 'ole32::CoCreateGuid(g .r0) i.r1'
  IntCmp $1 0 +1 failed failed
  StrCpy $1 "$InstallParent.Atrium-Setup-$0"
  System::Call 'kernel32::CreateDirectoryW(w r1, p 0) i.r0'
  IntCmp $0 0 failed
  StrCpy $StageDir $1

  StrCpy $InstallError "未能复制所有文件。请检查磁盘空间和写入权限后重试。"
  ClearErrors
  SetOutPath "$StageDir"
  IfErrors failed
  File /r "${PAYLOAD}\*"
  IfErrors failed
  StrCpy $InstallError "安装包不完整。请重新获取完整的安装包。"
  IfFileExists "$StageDir\Atrium.exe" 0 failed
  IfFileExists "$StageDir\Settings\Atrium.Settings.exe" 0 failed
  IfFileExists "$StageDir\package-manifest.json" 0 failed
  IfFileExists "$StageDir\Uninstall.ps1" 0 failed
  SetOutPath "$TEMP"

  Call ValidateTarget
  StrCmp $InstallError "" 0 failed
  StrCmp $UpgradeTarget 1 upgrade
  StrCmp $ConfirmedUpgradePath "" fresh
  StrCpy $InstallError "确认后安装目录已发生变化。未发布新版，请重新核对目录。"
  Goto failed
fresh:
  StrCpy $InstallError "无法写入安装目录。请确认文件夹未被占用，并检查写入权限。"
  StrCmp $TargetExists 0 publish
  ; RemoveDirectory cannot remove content if the selected directory became non-empty.
  System::Call 'kernel32::RemoveDirectoryW(w "$INSTDIR") i.r0'
  IntCmp $0 0 failed
publish:
  System::Call 'kernel32::MoveFileExW(w "$StageDir", w "$INSTDIR", i 0) i.r0'
  IntCmp $0 0 restore_empty
  StrCpy $StageDir ""
  Goto done

upgrade:
  StrCpy $InstallError "未确认原位升级。请在安装向导中选择旧版目录并确认。"
  StrCmp $ConfirmedUpgradePath $INSTDIR 0 failed
  FileWrite $UpgradeLogHandle "stage=extracting-helper$\r$\n"
  StrCpy $InstallError "无法解包安全升级脚本。请检查临时目录的写入权限和磁盘空间。"
  ClearErrors
  InitPluginsDir
  IfErrors failed
  StrCmp $PLUGINSDIR "" failed
  SetOutPath "$PLUGINSDIR"
  IfErrors failed
!ifdef UPGRADE_TEST_ROOT
  File /oname=upgrade-transaction.ps1 "upgrade.ps1"
  File /oname=upgrade.ps1 "test-upgrade-entry.ps1"
!else
  File /oname=upgrade.ps1 "upgrade.ps1"
!endif
  IfErrors failed
  ; Do not leave the child's working directory in the directory containing System.dll.
  StrCpy $InstallError ""
  Call RunUpgradePowerShell
  StrCmp $InstallError "" 0 failed
  StrCmp $PowerShellExitCode 0 upgraded
  ClearErrors
  FileOpen $0 "$PLUGINSDIR\upgrade-result.txt" r
  IfErrors no_result
  FileReadUTF16LE $0 $InstallError
  FileClose $0
  StrCmp $InstallError "" no_result failed
no_result:
  FileWrite $UpgradeLogHandle "stage=helper-result-missing$\r$\n"
  StrCpy $InstallError "安全升级脚本退出，未返回结果（退出码 $PowerShellExitCode）。请先核对安装目录及备份。"
  Goto failed
upgraded:
  SetOutPath "$TEMP"
  FileWrite $UpgradeLogHandle "stage=upgraded$\r$\n"
  Call CloseUpgradeLog
  StrCpy $StageDir ""
  DetailPrint "已原位升级，未删除旧版或数据备份。"
  Goto done

restore_empty:
  StrCmp $TargetExists 0 failed
  System::Call 'kernel32::CreateDirectoryW(w "$INSTDIR", p 0) i.r0'
failed:
  StrCmp $UpgradeLogHandle "" +2
  FileWrite $UpgradeLogHandle "stage=setup-failed$\r$\n"
  Call CloseUpgradeLog
  Call DiscardStage
  StrCmp $UpgradeLog "" show_error
  StrLen $0 $UpgradeLog
  IntOp $0 ${NSIS_MAX_STRLEN} - $0
  IntOp $0 $0 - 12
  StrCpy $1 $InstallError $0
  StrCpy $InstallError "$1$\r$\n$\r$\n日志：$UpgradeLog"
show_error:
!ifdef UPGRADE_TEST_ROOT
  FileOpen $0 "${UPGRADE_TEST_ROOT}\dialog.txt" w
  IfErrors +3
  FileWriteUTF16LE /BOM $0 "$InstallError"
  FileClose $0
!endif
  MessageBox MB_OK|MB_ICONSTOP "$InstallError" /SD IDOK
  SetErrorLevel 1
  Abort

done:
SectionEnd
