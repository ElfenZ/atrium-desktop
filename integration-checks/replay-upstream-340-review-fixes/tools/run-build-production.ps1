$ErrorActionPreference = 'Stop'
$repo = 'C:\Program File\System\Atrium-Dev\atrium-sync-340'
$env:CMAKE_BUILD_PARALLEL_LEVEL = '6'
$env:RestoreSources = 'https://api.nuget.org/v3/index.json'
$env:NuGetAudit = 'false'
$env:DOTNET_GENERATE_ASPNET_CERTIFICATE = 'false'
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
$env:DOTNET_NOLOGO = '1'
Push-Location $repo
try {
    & '.\tools\build.ps1' -Configuration Release -Ninja -Zip
    $rc = $LASTEXITCODE
} finally {
    Pop-Location
}
exit $rc
