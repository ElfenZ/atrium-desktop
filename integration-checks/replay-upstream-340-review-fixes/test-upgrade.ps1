# Exercises the actual upgrade transaction against files below an isolated fixture directory.
# Every test supplies its own process boundary; no Atrium binary or installer is executed.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'upgrade.ps1')

$utf8 = New-Object System.Text.UTF8Encoding($false)
$root = Join-Path $PSScriptRoot ('upgrade-fixtures-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($root)

function Write-Text([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, $Text, $utf8)
}

function New-FakeDistribution([string]$Directory, [string]$Image, [string]$Version) {
    $settings = Join-Path $Directory 'Settings'
    [void][IO.Directory]::CreateDirectory($settings)
    $core = Join-Path $Directory 'Atrium.exe'
    Write-Text $core $Image
    Write-Text (Join-Path $settings 'Atrium.Settings.exe') 'fake settings binary, never executed'
    $manifest = [ordered]@{
        schema = 1
        version = $Version
        files = @(
            @{ path = 'Atrium.exe'; sha256 = (Get-FileHash -LiteralPath $core -Algorithm SHA256).Hash.ToLowerInvariant() }
            @{ path = 'Settings\Atrium.Settings.exe'; sha256 = (Get-FileHash -LiteralPath (Join-Path $settings 'Atrium.Settings.exe') -Algorithm SHA256).Hash.ToLowerInvariant() }
        )
    }
    Write-Text (Join-Path $Directory 'package-manifest.json') ($manifest | ConvertTo-Json -Depth 5 -Compress)
}

function New-Fixture([string]$Case, [string]$Record = '{"taskbarHidden":true,"autoHide":true,"quiet":false}', [switch]$SameCore) {
    $caseRoot = Join-Path $root $Case
    $old = Join-Path $caseRoot 'Atrium'
    $staged = Join-Path $caseRoot '.Atrium-Setup-stage'
    $data = Join-Path $caseRoot 'LocalAppData\Atrium'
    [void][IO.Directory]::CreateDirectory((Join-Path $data 'widgets'))
    $oldImage = if ($SameCore) { 'new core' } else { 'older core' }
    New-FakeDistribution $old $oldImage '3.3.0'
    New-FakeDistribution $staged 'new core' '3.4.0'
    Write-Text (Join-Path $old 'only-in-old.txt') 'keep me in the old directory backup'
    Write-Text (Join-Path $data 'settings.json') '{"hideBanners":true}'
    Write-Text (Join-Path $data 'widgets\layout.json') '{"keep":true}'
    $state = Join-Path $data 'system.json'
    if ($Record) { Write-Text $state $Record }
    [pscustomobject]@{ Old = $old; Stage = $staged; Data = $data; State = $state; Record = $Record; OldImage = $oldImage }
}

function Check([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}

function Check-OldIntact($Fixture) {
    Check ([IO.File]::ReadAllText((Join-Path $Fixture.Old 'Atrium.exe')) -ceq $Fixture.OldImage) 'Old core not available at original path'
    Check ([IO.File]::Exists((Join-Path $Fixture.Old 'only-in-old.txt'))) 'Old side file was lost'
    Check ([IO.File]::ReadAllText((Join-Path $Fixture.Data 'settings.json')) -ceq '{"hideBanners":true}') 'Existing preferences changed'
    if ($Fixture.Record) {
        Check ([IO.File]::ReadAllText($Fixture.State) -ceq $Fixture.Record) 'Upgrade rewrote the existing recovery record'
    } else {
        Check (![IO.File]::Exists($Fixture.State)) 'Upgrade created a recovery record'
    }
}

$noProcesses = { param($InstallDirectory) }
$noExit = { param($Core, $CorePath, $ExpectedSha256) throw 'Unexpected exit request' }
function Invoke-FixtureUpgrade($Fixture, [scriptblock]$GetProcesses = $noProcesses, [scriptblock]$ExitCore = $noExit) {
    Invoke-AtriumUpgrade -InstallDirectory $Fixture.Old -StagingDirectory $Fixture.Stage -DataDirectory $Fixture.Data -GetProcesses $GetProcesses -ExitCore $ExitCore
}

function Expect-Blocked([scriptblock]$Attempt, [string]$Description) {
    try { & $Attempt | Out-Null }
    catch { return $_.Exception.Message }
    throw ('Unsafe scenario did not stop: ' + $Description)
}

$fixture = New-Fixture 'stopped' '{"taskbarHidden":true,"autoHide":true,"quiet":true,"autoPlayBanner":true}'
$result = Invoke-FixtureUpgrade $fixture
Check ([IO.File]::ReadAllText((Join-Path $fixture.Old 'Atrium.exe')) -ceq 'new core') 'New distribution was not published'
Check ([IO.File]::ReadAllText((Join-Path $result.OldBackupPath 'Atrium.exe')) -ceq 'older core') 'Backup lacks old core'
Check ([IO.File]::Exists((Join-Path $result.OldBackupPath 'only-in-old.txt'))) 'Old side file was not retained'
Check (![IO.File]::Exists((Join-Path $fixture.Old 'only-in-old.txt'))) 'Upgrade overlaid rather than replaced the old directory'
Check ([IO.File]::ReadAllText((Join-Path $result.DataBackupPath 'widgets\layout.json')) -ceq '{"keep":true}') 'Nested data was not backed up'
Check ([IO.File]::ReadAllText((Join-Path $result.DataBackupPath 'system.json')) -ceq $fixture.Record) 'Backup altered legacy recovery flags'
Check ([IO.File]::ReadAllText($fixture.State) -ceq $fixture.Record) 'Stopped version recovery state was modified'
Write-Host 'PASS stopped old installation: clean replacement, full data backup, no state rewrite'

$fixture = New-Fixture 'foreign'
[IO.File]::Delete((Join-Path $fixture.Old 'package-manifest.json'))
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture } 'foreign nonempty directory')
Check-OldIntact $fixture
$fixture = New-Fixture 'bad-identity'
Write-Text (Join-Path $fixture.Old 'Atrium.exe') 'not the executable in the manifest'
$fixture.OldImage = 'not the executable in the manifest'
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture } 'core and manifest identity mismatch')
Check-OldIntact $fixture
Write-Host 'PASS unrelated nonempty directory and invalid package identity are rejected'

$script:FakeRunning = $true
$script:ExitCalls = 0
$script:FakePath = ''
$script:IncludeGuard = $false
$script:FakeLog = $null
$fakeProcess = {
    param($InstallDirectory)
    if ($script:FakeRunning) {
        [pscustomobject]@{ Id = 41000; Name = 'Atrium.exe'; Path = $script:FakePath; Role = 'Core' }
        if ($script:IncludeGuard) {
            [pscustomobject]@{ Id = 41001; Name = 'Atrium.exe'; Path = $script:FakePath; Role = 'Guard'; CoreId = 41000 }
        }
    }
}
$fakeExit = {
    param($Core, $CorePath, $ExpectedSha256)
    Check ($Core.Id -eq 41000 -and $CorePath -ceq $script:FakePath) 'Wrong exit target'
    $script:ExitCalls++
    if ($script:FakeLog) {
        $script:FakeLog.Dispose()
        $script:FakeLog = $null
    }
    $script:FakeRunning = $false
}

foreach ($entry in @(
    @{ Name = 'quiet'; Record = '{"quiet":true,"autoPlayBanner":false}' }
    @{ Name = 'autoplay'; Record = '{"quiet":false,"autoPlayBanner":true}' }
    @{ Name = 'corrupt'; Record = '{"quiet":' }
    @{ Name = 'missing'; Record = '' }
    @{ Name = 'ambiguous'; Record = '{"quiet":true,"quiet":false}' }
)) {
    $fixture = New-Fixture ('active-' + $entry.Name) $entry.Record -SameCore
    $script:FakeRunning = $true
    $script:ExitCalls = 0
    $script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
    [void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $fakeProcess $fakeExit } $entry.Name)
    Check ($script:ExitCalls -eq 0) ('An unsafe record caused an exit request: ' + $entry.Name)
    Check-OldIntact $fixture
}
Write-Host 'PASS active unsafe, corrupt, absent, and ambiguous records stop before exit'

$fixture = New-Fixture 'unknown-live-binary'
$script:FakeRunning = $true
$script:ExitCalls = 0
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $fakeProcess $fakeExit } 'unknown running binary')
Check ($script:ExitCalls -eq 0) 'Unapproved binary received a quit request'
Check-OldIntact $fixture
$fixture = New-Fixture 'different-live-directory' -SameCore
$script:FakePath = Join-Path $fixture.Stage 'Atrium.exe'
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $fakeProcess $fakeExit } 'different installation running')
Check ($script:ExitCalls -eq 0) 'Process from a different installation received a quit request'
Check-OldIntact $fixture
$fixture = New-Fixture 'orphan-guard' -SameCore
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
$orphanGuard = { param($InstallDirectory) [pscustomobject]@{ Id = 41001; Name = 'Atrium.exe'; Path = $script:FakePath; Role = 'Guard'; CoreId = 41000 } }
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $orphanGuard $fakeExit } 'orphan guard')
Check ($script:ExitCalls -eq 0) 'Orphan guard received a quit request'
Check-OldIntact $fixture
Write-Host 'PASS unknown binary, wrong-directory process, and orphan guard are rejected'

$fixture = New-Fixture 'safe-live' -SameCore
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
$script:FakeRunning = $true
$script:ExitCalls = 0
$script:IncludeGuard = $true
$logDirectory = Join-Path $fixture.Data 'logs'
[void][IO.Directory]::CreateDirectory($logDirectory)
$fakeLogPath = Join-Path $logDirectory 'core.log'
Write-Text $fakeLogPath 'old runtime log'
# The reviewed legacy logger holds an append handle with read/write/delete sharing until normal exit.
$logShare = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
$script:FakeLog = [IO.File]::Open($fakeLogPath, [IO.FileMode]::Append, [IO.FileAccess]::Write, $logShare)
try { $result = Invoke-FixtureUpgrade $fixture $fakeProcess $fakeExit }
finally {
    if ($script:FakeLog) { $script:FakeLog.Dispose(); $script:FakeLog = $null }
    $script:IncludeGuard = $false
}
Check ($script:ExitCalls -eq 1 -and !$script:FakeRunning) 'Approved core did not receive exactly one quit request'
Check ([IO.File]::Exists((Join-Path $result.OldBackupPath 'only-in-old.txt'))) 'Backup absent after safe simulated quit'
Check ([IO.File]::ReadAllText($result.OriginalSystemRecordBackupPath) -ceq $fixture.Record) 'Pre-exit record was not backed up'
Check ([IO.File]::ReadAllText((Join-Path $result.DataBackupPath 'system.json')) -ceq $fixture.Record) 'Original record was not backed up'
Check ([IO.File]::ReadAllText((Join-Path $result.DataBackupPath 'logs\core.log')) -ceq 'old runtime log') 'The formerly open runtime log was not backed up'
Check ([IO.File]::ReadAllText($fixture.State) -ceq $fixture.Record) 'Safe upgrade rewrote the recovery record'
Write-Host 'PASS reviewed core with safely parsed record can exit with its guard and upgrade'

$fixture = New-Fixture 'cleared-on-quit' -SameCore
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
$script:FakeState = $fixture.State
$script:FakeRunning = $true
$script:ExitCalls = 0
$normalCleanup = {
    param($Core, $CorePath, $ExpectedSha256)
    & $fakeExit $Core $CorePath $ExpectedSha256
    [IO.File]::Delete($script:FakeState) # Simulate the old core's own taskbar recovery cleanup.
}
$result = Invoke-FixtureUpgrade $fixture $fakeProcess $normalCleanup
Check ([IO.File]::ReadAllText($result.OriginalSystemRecordBackupPath) -ceq $fixture.Record) 'Normal cleanup lost the pre-exit record'
Check (![IO.File]::Exists($fixture.State)) 'Upgrade recreated a record cleared by the old core'
Check ([IO.File]::Exists((Join-Path $result.DataBackupPath 'settings.json'))) 'Normal cleanup prevented full data backup'
Write-Host 'PASS pre-exit record backup survives the old core clearing its own taskbar record'

$fixture = New-Fixture 'unresponsive' -SameCore
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
$script:FakeRunning = $true
$script:ExitCalls = 0
$refuseExit = { param($Core, $CorePath, $ExpectedSha256) $script:ExitCalls++; throw 'Simulated graceful-exit timeout' }
[void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $fakeProcess $refuseExit } 'unresponsive core')
Check ($script:ExitCalls -eq 1 -and $script:FakeRunning) 'Unresponsive core was not left alone'
Check-OldIntact $fixture
Write-Host 'PASS failed graceful exit leaves the old installation in place'

$fixture = New-Fixture 'locked-data' -SameCore
$script:FakePath = Join-Path $fixture.Old 'Atrium.exe'
$script:FakeRunning = $true
$script:ExitCalls = 0
$locked = [IO.File]::Open((Join-Path $fixture.Data 'settings.json'), 'Open', 'ReadWrite', 'None')
try {
    [void](Expect-Blocked { Invoke-FixtureUpgrade $fixture $fakeProcess $fakeExit } 'backup source file is locked')
    Check ($script:ExitCalls -eq 0 -and $script:FakeRunning) 'An incomplete backup allowed an exit request'
} finally { $locked.Dispose() }
Check-OldIntact $fixture
Write-Host 'PASS a locked backup source aborts before exit or moving the old installation'

# Deny deletion/renaming of only the fake stage directory after all input files remain readable.
# A real same-volume rename fails at publish, exercising the real rollback rename rather than mocking it.
Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class AtriumUpgradeFixtureNative {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern SafeFileHandle CreateFile(string name, uint access, uint share, System.IntPtr security,
        uint disposition, uint flags, System.IntPtr template);
}
'@
$fixture = New-Fixture 'publication-lock'
# FILE_LIST_DIRECTORY participates in share checks; FILE_READ_ATTRIBUTES alone does not.
$lock = [AtriumUpgradeFixtureNative]::CreateFile($fixture.Stage, 0x81, 3, [IntPtr]::Zero, 3, 0x02000000, [IntPtr]::Zero)
try {
    Check (!$lock.IsInvalid) 'Unable to open the isolated stage directory without delete sharing'
    $message = Expect-Blocked { Invoke-FixtureUpgrade $fixture } 'stage directory locked against rename'
    Check-OldIntact $fixture
    Check ([IO.File]::Exists((Join-Path $fixture.Stage 'Atrium.exe'))) 'Locked new payload was not preserved for cleanup'
    Check ($message.Length -gt 0) 'Publication failure had no explanation'
} finally { $lock.Dispose() }
Write-Host 'PASS locked publication restores the original directory via a real rename'

Write-Host "Upgrade transaction fixtures passed: $root"
