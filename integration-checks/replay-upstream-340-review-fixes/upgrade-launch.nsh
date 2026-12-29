; NSIS 3.x's Unicode stub is x86. Use native PowerShell and capture its full
; stdout/stderr directly, including startup errors before the script body runs.
Var UpgradeLog
Var UpgradeLogHandle
Var UpgradeSecurityAttributes
Var PowerShellExitCode

Function OpenUpgradeLog
  StrCpy $InstallError "无法创建安全升级日志。请检查临时目录的写入权限和磁盘空间。"
  System::Call 'ole32::CoCreateGuid(g .r0) i.r1'
  IntCmp $1 0 0 done done
  StrCpy $UpgradeLog "${UPGRADE_LOG_DIR}\Atrium-upgrade-$0.log"
  ; SECURITY_ATTRIBUTES: permit the PowerShell child to inherit this append-only handle.
  System::Call '*(i 12, p 0, i 1) p.s'
  Pop $UpgradeSecurityAttributes
  System::Call 'kernel32::CreateFileW(w "$UpgradeLog", i 4, i 1, p $UpgradeSecurityAttributes, i 1, i 0x80, p 0) p.r0 ?e'
  Pop $1
  StrCmp $0 -1 0 opened
  StrCpy $InstallError "无法创建安全升级日志（Windows 错误 $1）：$UpgradeLog"
  StrCpy $UpgradeLog ""
  Goto done
opened:
  StrCpy $UpgradeLogHandle $0
  ClearErrors
  FileWrite $UpgradeLogHandle "stage=extracting-payload$\r$\n"
  IfErrors done
  StrCpy $InstallError ""
done:
FunctionEnd

Function CloseUpgradeLog
  StrCmp $UpgradeLogHandle "" +3
  FileClose $UpgradeLogHandle
  StrCpy $UpgradeLogHandle ""
  StrCmp $UpgradeSecurityAttributes "" +3
  System::Free $UpgradeSecurityAttributes
  StrCpy $UpgradeSecurityAttributes ""
FunctionEnd

Function RunUpgradePowerShell
  StrCpy $PowerShellExitCode ""
  StrCpy $0 "${UPGRADE_POWERSHELL}"
  StrCpy $1 '"$0" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\upgrade.ps1" -InstallDirectory "$INSTDIR" -StagingDirectory "$StageDir"'
  ; Stop if the command cannot fit a single NSIS string. The paths contain no quotes.
  StrLen $2 $1
  !define /math UPGRADE_COMMAND_LIMIT ${NSIS_MAX_STRLEN} - 1
  IntCmp $2 ${UPGRADE_COMMAND_LIMIT} command_too_long launch command_too_long
command_too_long:
  FileWrite $UpgradeLogHandle "stage=command-line-too-long$\r$\n"
  StrCpy $InstallError "安全升级命令过长。请缩短安装目录路径。"
  Return
launch:
  FileWrite $UpgradeLogHandle "stage=starting-powershell$\r$\n"
  System::Call 'kernel32::CreateFileW(w "NUL", i 0x80000000, i 3, p $UpgradeSecurityAttributes, i 3, i 0x80, p 0) p.r2 ?e'
  Pop $3
  StrCmp $2 -1 start_failed
  ; STARTUPINFOW and PROCESS_INFORMATION are the x86 structures. A trusted
  ; working directory keeps the NSIS System.dll out of Add-Type resolution.
  System::Call '*(i 68, p 0, p 0, p 0, i 0, i 0, i 0, i 0, i 0, i 0, i 0, i 0x100, i 0, p 0, p r2, p $UpgradeLogHandle, p $UpgradeLogHandle) p.r3'
  System::Call '*(p 0, p 0, i 0, i 0) p.r4'
  System::Call 'kernel32::CreateProcessW(w r0, w r1, p 0, p 0, i 1, i 0x08000000, p 0, w "$WINDIR", p r3, p r4) i.r5 ?e'
  Pop $1
  System::Call 'kernel32::CloseHandle(p r2)'
  System::Free $3
  System::Call '*$4(p .r6, p .r7)'
  System::Free $4
  StrCmp $5 0 0 started
  StrCpy $3 $1
start_failed:
  FileWrite $UpgradeLogHandle "stage=powershell-not-started win32_error=$3$\r$\n"
  StrCpy $InstallError "无法启动 Windows PowerShell（Windows 错误 $3）。"
  System::Call 'kernel32::FormatMessageW(i 0x12ff, p 0, i r3, i 0, w .r4, i ${NSIS_MAX_STRLEN}, p 0) i.r5'
  StrCmp $5 0 +2
  StrCpy $InstallError "$InstallError $4"
  Return
started:
  System::Call 'kernel32::CloseHandle(p r7)'
  System::Call 'kernel32::WaitForSingleObject(p r6, i -1) i.r0 ?e'
  Pop $1
  StrCmp $0 0 0 status_failed
  System::Call 'kernel32::GetExitCodeProcess(p r6, *i .r0) i.r2 ?e'
  Pop $1
  StrCmp $2 0 status_failed
  System::Call 'kernel32::CloseHandle(p r6)'
  StrCpy $PowerShellExitCode $0
  FileWrite $UpgradeLogHandle "$\r$\nstage=powershell-exited exit_code=$PowerShellExitCode$\r$\n"
  Return
status_failed:
  System::Call 'kernel32::CloseHandle(p r6)'
  ; Do not remove staging if the transaction's process state is unconfirmed.
  StrCpy $StageDir ""
  FileWrite $UpgradeLogHandle "stage=powershell-status-unknown win32_error=$1$\r$\n"
  StrCpy $InstallError "无法读取安全升级脚本的退出状态（Windows 错误 $1）。请先核对安装目录及备份。"
FunctionEnd
