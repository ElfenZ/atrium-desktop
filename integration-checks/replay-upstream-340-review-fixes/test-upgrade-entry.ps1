param(
    [string]$InstallDirectory,
    [string]$StagingDirectory
)

# This entry is never embedded in a production setup. It never discovers or exits processes.
$testInstall = $InstallDirectory
$testStage = $StagingDirectory
. (Join-Path $PSScriptRoot 'upgrade-transaction.ps1')
exit (Invoke-AtriumUpgradeEntry -ResultPath (Join-Path $PSScriptRoot 'upgrade-result.txt') -Transaction {
    if (![Environment]::Is64BitProcess -or [Environment]::CurrentDirectory -ine $env:WINDIR) {
        throw 'The fixture did not launch native PowerShell from the Windows directory.'
    }
    $fixture = [IO.Path]::GetDirectoryName($testInstall)
    Invoke-AtriumUpgrade -InstallDirectory $testInstall -StagingDirectory $testStage `
        -DataDirectory ([IO.Path]::Combine($fixture, 'data')) -GetProcesses { param($Directory) } `
        -ExitCore { throw 'A fixture must not exit any process.' }
})
