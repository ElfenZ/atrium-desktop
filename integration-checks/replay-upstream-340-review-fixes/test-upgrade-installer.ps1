# Run with Windows PowerShell 5.1. Each /S installer is compiled for its own
# fixture and leaves its setup, logs, and backups in that directory for inspection.
param([string]$MakeNsis = 'C:\Program Files (x86)\NSIS\makensis.exe')

$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot ('installer-fixtures-' + [guid]::NewGuid().ToString('N'))
$utf8 = [Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = $utf8

function Check([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}

function Write-Text([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, $Text, $utf8)
}

function New-Distribution([string]$Path, [string]$Core) {
    [void][IO.Directory]::CreateDirectory((Join-Path $Path 'Settings'))
    $corePath = Join-Path $Path 'Atrium.exe'
    Write-Text $corePath $Core
    Write-Text (Join-Path $Path 'Settings\Atrium.Settings.exe') 'fixture, not an executable'
    Write-Text (Join-Path $Path 'Uninstall.ps1') 'throw "Fixtures must not run uninstall."'
    $manifest = @{ schema = 1; files = @(@{ path = 'Atrium.exe'; sha256 = (Get-FileHash -LiteralPath $corePath).Hash }) }
    Write-Text (Join-Path $Path 'package-manifest.json') ($manifest | ConvertTo-Json -Depth 4 -Compress)
}

foreach ($case in @('success', 'refused', 'launch-failed')) {
    $fixture = Join-Path $root ($case + ' 安装 & 数据')
    $installed = Join-Path $fixture 'installed'
    $data = Join-Path $fixture 'data'
    $record = Join-Path $data 'system.json'
    $state = '{"taskbarHidden":true,"quiet":true,"autoPlayBanner":true}'

    New-Distribution $installed 'old core'
    New-Distribution (Join-Path $fixture 'payload') 'new core'
    Write-Text (Join-Path $installed 'old-only.txt') 'must be kept in backup'
    [void][IO.Directory]::CreateDirectory((Join-Path $data 'widgets'))
    Write-Text $record $state
    Write-Text (Join-Path $data 'widgets\layout.json') 'existing settings'

    $expectedOld = 'old core'
    if ($case -eq 'refused') {
        $expectedOld = 'core does not match manifest'
        Write-Text (Join-Path $installed 'Atrium.exe') $expectedOld
    }

    $arguments = @('/V3', "/DUPGRADE_TEST_ROOT=$fixture")
    if ($case -eq 'launch-failed') { $arguments += '/DUPGRADE_TEST_NO_POWERSHELL' }
    $arguments += (Join-Path $PSScriptRoot 'setup.nsi')
    $compileLog = Join-Path $fixture 'compile.log'
    & $MakeNsis @arguments > $compileLog
    Check ($LASTEXITCODE -eq 0) "NSIS fixture compilation failed. See $compileLog"

    $temp = Join-Path $fixture 'temp'
    [void][IO.Directory]::CreateDirectory($temp)
    $previousTemp, $previousTmp = $env:TEMP, $env:TMP
    try {
        $env:TEMP = $env:TMP = $temp
        $installer = Start-Process -FilePath (Join-Path $fixture 'setup-test.exe') -ArgumentList '/S' -PassThru
    } finally {
        $env:TEMP, $env:TMP = $previousTemp, $previousTmp
    }
    Check ($installer.WaitForExit(30000)) "Isolated NSIS setup did not exit: $fixture"
    $log = @(Get-ChildItem -LiteralPath $fixture -Filter 'Atrium-upgrade-*.log' -File)
    Check ($log.Count -eq 1) "Expected one persistent diagnostic log: $fixture"
    $trace = [IO.File]::ReadAllText($log[0].FullName, $utf8)
    Check ($trace.Contains('stage=extracting-payload') -and $trace.Contains('stage=extracting-helper') -and
        $trace.Contains('stage=starting-powershell')) "Missing installer phases: $($log[0].FullName)"
    Check ([IO.File]::ReadAllText($record) -ceq $state) 'Original system.json changed'
    Check (@(Get-ChildItem -LiteralPath $fixture -Directory -Filter '.Atrium-Setup-*').Count -eq 0) 'Staging directory was not cleaned up'
    $oldBackups = @(Get-ChildItem -LiteralPath $fixture -Directory -Filter 'installed.backup-*')
    $dataBackups = @(Get-ChildItem -LiteralPath $fixture -Directory -Filter 'data.data-backup-*')
    $currentCore = [IO.File]::ReadAllText((Join-Path $installed 'Atrium.exe'))

    if ($case -eq 'success') {
        Check ($installer.ExitCode -eq 0 -and $currentCore -ceq 'new core') 'Installer did not publish the new payload'
        Check (![IO.File]::Exists((Join-Path $installed 'old-only.txt'))) 'Old files were overlaid into the new installation'
        Check ($oldBackups.Count -eq 1 -and [IO.File]::ReadAllText((Join-Path $oldBackups[0].FullName 'Atrium.exe')) -ceq 'old core' -and
            [IO.File]::Exists((Join-Path $oldBackups[0].FullName 'old-only.txt'))) 'Old installation backup is incomplete'
        Check ($dataBackups.Count -eq 1 -and [IO.File]::ReadAllText((Join-Path $dataBackups[0].FullName 'widgets\layout.json')) -ceq 'existing settings' -and
            [IO.File]::ReadAllText((Join-Path $dataBackups[0].FullName 'system.json')) -ceq $state) 'Data backup is incomplete'
        Check ($trace.Contains('stage=transaction-completed') -and $trace.Contains('stage=powershell-exited exit_code=0') -and
            $trace.Contains('stage=upgraded')) 'Missing success and exit status'
    } else {
        Check ($installer.ExitCode -eq 1 -and $currentCore -ceq $expectedOld -and [IO.File]::Exists((Join-Path $installed 'old-only.txt'))) 'Failed setup changed the installed files'
        Check ($oldBackups.Count -eq 0 -and $dataBackups.Count -eq 0) 'Failed setup touched the backup paths'
        $dialog = [IO.File]::ReadAllText((Join-Path $fixture 'dialog.txt'))
        Check ($dialog.Contains($log[0].FullName)) 'Failure message does not show its log path'
        if ($case -eq 'refused') {
            $reason = 'Atrium.exe 与清单中的哈希不一致'
            Check ($trace.Contains('stage=transaction-failed') -and $trace.Contains('stage=powershell-exited exit_code=1') -and
                $trace.Contains($reason) -and $dialog.Contains($reason)) 'PowerShell exit, stderr, or rejection message is missing'
        } else {
            # The Win32 system message uses the setup's UI language, not this PowerShell host's culture.
            Check (!$trace.Contains('stage=transaction-started') -and $trace.Contains('stage=powershell-not-started win32_error=2') -and
                $dialog -match 'Windows 错误 2）。 +\S') "Expected the launch error and its system message. Log: $($log[0].FullName) Dialog: $dialog"
        }
    }
    Write-Host "PASS $case — $($log[0].FullName)"
}
Write-Host "Isolated installer fixtures: $root"
