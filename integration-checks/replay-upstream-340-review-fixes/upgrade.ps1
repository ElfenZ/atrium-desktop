param(
    [string]$InstallDirectory,
    [string]$StagingDirectory,
    [string]$ResultFile = (Join-Path $PSScriptRoot 'upgrade-result.txt')
)

# Keep Win32 operations at the boundary; dot-sourcing does not load native code or run an upgrade.
function Initialize-AtriumUpgradeNative {
    if ('AtriumSetup.UpgradeNative' -as [type]) { return }
    Add-Type -ErrorAction Stop -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace AtriumSetup {
    public static class UpgradeNative {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint GetFileAttributes(string path);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint GetLongPathName(string path, StringBuilder buffer, uint size);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint QueryDosDevice(string device, StringBuilder buffer, uint size);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool CreateDirectory(string path, IntPtr security);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool MoveFileEx(string source, string destination, uint flags);
        [DllImport("shell32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CommandLineToArgvW(string commandLine, out int count);
        [DllImport("kernel32.dll")]
        private static extern IntPtr LocalFree(IntPtr memory);
        [DllImport("ntdll.dll")]
        private static extern int NtQueryInformationProcess(SafeHandle process, int infoClass,
            ref IntPtr imageFile, int length, IntPtr returnLength);

        public static int AttributesOrMissing(string path) {
            uint attributes = GetFileAttributes(path);
            if (attributes != UInt32.MaxValue) return (int)attributes;
            int error = Marshal.GetLastWin32Error();
            if (error == 2 || error == 3) return -1;
            throw new Win32Exception(error);
        }

        public static string LongPath(string path) {
            StringBuilder buffer = new StringBuilder(32768);
            uint length = GetLongPathName(path, buffer, (uint)buffer.Capacity);
            if (length == 0 || length >= buffer.Capacity) throw new Win32Exception();
            return buffer.ToString();
        }

        public static bool IsPhysicalDrive(string device) {
            StringBuilder buffer = new StringBuilder(32768);
            if (QueryDosDevice(device, buffer, (uint)buffer.Capacity) == 0) throw new Win32Exception();
            return buffer.ToString().StartsWith(@"\Device\", StringComparison.OrdinalIgnoreCase);
        }

        public static void CreateNewDirectory(string path) {
            if (!CreateDirectory(path, IntPtr.Zero)) throw new Win32Exception();
        }

        public static void RenameNoReplace(string source, string destination) {
            // No MOVEFILE_REPLACE_EXISTING and no MOVEFILE_COPY_ALLOWED.
            if (!MoveFileEx(source, destination, 0)) throw new Win32Exception();
        }

        public static string[] SplitCommandLine(string commandLine) {
            int count;
            IntPtr argv = CommandLineToArgvW(commandLine, out count);
            if (argv == IntPtr.Zero) throw new Win32Exception();
            try {
                string[] args = new string[count];
                for (int i = 0; i < count; i++)
                    args[i] = Marshal.PtrToStringUni(Marshal.ReadIntPtr(argv, i * IntPtr.Size));
                return args;
            } finally { LocalFree(argv); }
        }

        public static bool IsRunningImage(SafeHandle process, SafeFileHandle file) {
            // ProcessImageFileMapping tests the open file against the process's image section.
            // A matching process path alone cannot identify a file replaced since launch.
            bool addedRef = false;
            try {
                file.DangerousAddRef(ref addedRef);
                IntPtr handle = file.DangerousGetHandle();
                return NtQueryInformationProcess(process, 44, ref handle, IntPtr.Size, IntPtr.Zero) == 0;
            } finally { if (addedRef) file.DangerousRelease(); }
        }
    }
}
'@
}

function Get-AtriumCheckedDirectory {
    param([string]$Path, [switch]$AllowMissing)

    if ($Path -notmatch '^[A-Za-z]:\\[^\\]' -or $Path.Substring(3) -match '[/:<>"|?*\x00-\x1f]') {
        throw "路径必须是本机磁盘上的绝对路径：$Path"
    }
    $pathWithoutTrailingSlash = $Path.TrimEnd('\')
    $parts = $pathWithoutTrailingSlash.Substring(3).Split('\')
    foreach ($part in $parts) {
        if (!$part -or $part -match '[. ]$' -or $part -match '^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(?:\.|$)') {
            throw "路径包含可能指向其他位置的名称：$Path"
        }
    }
    $drive = $pathWithoutTrailingSlash.Substring(0, 3)
    if (([IO.DriveInfo]::new($drive)).DriveType -ne [IO.DriveType]::Fixed -or
        ![AtriumSetup.UpgradeNative]::IsPhysicalDrive($drive.Substring(0, 2))) {
        throw "路径不在本机固定磁盘上：$Path"
    }

    $current = $drive
    $exists = $true
    foreach ($part in $parts) {
        $current = [IO.Path]::Combine($current, $part)
        $attributes = [AtriumSetup.UpgradeNative]::AttributesOrMissing($current)
        if ($attributes -eq -1) {
            if (!$AllowMissing) { throw "找不到文件夹：$current" }
            $exists = $false
            continue
        }
        if (!$exists -or ($attributes -band 0x410) -ne 0x10) {
            throw "路径不是普通文件夹，或包含链接：$current"
        }
        $current = [AtriumSetup.UpgradeNative]::LongPath($current)
    }
    [pscustomobject]@{ Path = $current; Exists = $exists }
}

function Test-AtriumSameOrChildPath {
    param([string]$Path, [string]$Parent)
    return $Path.Equals($Parent, [StringComparison]::OrdinalIgnoreCase) -or
        $Path.StartsWith($Parent + '\', [StringComparison]::OrdinalIgnoreCase)
}

function Assert-AtriumRegularFile {
    param([string]$Path)
    $attributes = [AtriumSetup.UpgradeNative]::AttributesOrMissing($Path)
    if ($attributes -eq -1 -or ($attributes -band 0x410) -ne 0) {
        throw "文件缺失或不是普通文件：$Path"
    }
}

function Read-AtriumUtf8File {
    param([string]$Path)
    Assert-AtriumRegularFile $Path
    $utf8 = [Text.UTF8Encoding]::new($false, $true)
    $text = $utf8.GetString([IO.File]::ReadAllBytes($Path))
    if ($text.StartsWith([string][char]0xFEFF, [StringComparison]::Ordinal)) { return $text.Substring(1) }
    return $text
}

function Get-AtriumPackageCoreHash {
    param([string]$Directory, [string]$Label)
    try {
        $corePath = [IO.Path]::Combine($Directory, 'Atrium.exe')
        Assert-AtriumRegularFile $corePath
        $manifestText = Read-AtriumUtf8File ([IO.Path]::Combine($Directory, 'package-manifest.json'))
        if (!$manifestText.TrimStart().StartsWith('{')) { throw '清单必须是 JSON 对象。' }
        $manifest = ConvertFrom-Json -InputObject $manifestText -ErrorAction Stop
        if (($manifest.schema -isnot [int] -and $manifest.schema -isnot [long]) -or $manifest.schema -ne 1 -or
            $manifest.files -isnot [array] -or $manifest.files.Count -eq 0) {
            throw '清单必须包含 schema 1 和文件列表。'
        }
        $coreEntry = @($manifest.files | Where-Object {
            $_.path -is [string] -and $_.path.Equals('Atrium.exe', [StringComparison]::OrdinalIgnoreCase)
        })
        if ($coreEntry.Count -ne 1 -or $coreEntry[0].sha256 -isnot [string] -or $coreEntry[0].sha256 -notmatch '\A[0-9a-f]{64}\z') {
            throw '清单必须有且只有一条有效的 Atrium.exe 哈希。'
        }
        $sha256 = (Get-FileHash -LiteralPath $corePath -Algorithm SHA256 -ErrorAction Stop).Hash
        if ($sha256 -ne $coreEntry[0].sha256) { throw 'Atrium.exe 与清单中的哈希不一致。' }
        return $sha256
    } catch {
        throw "无法核验${Label}：$($_.Exception.Message)"
    }
}

function Read-AtriumExitRecord {
    param([string]$DataDirectory)
    $statePath = [IO.Path]::Combine($DataDirectory, 'system.json')
    try {
        $null = Get-AtriumCheckedDirectory $DataDirectory
        Assert-AtriumRegularFile $statePath
        $bytes = [IO.File]::ReadAllBytes($statePath)
        $text = [Text.UTF8Encoding]::new($false, $true).GetString($bytes)
        if ($text.StartsWith([string][char]0xFEFF, [StringComparison]::Ordinal)) { $text = $text.Substring(1) }
        # Old and new Core emit a flat object of Boolean flags and an optional quietRestore string.
        # Validate the grammar first: ConvertFrom-Json in Windows PowerShell can discard duplicate keys.
        $ws = '[ \t\r\n]*'
        $quoted = '"(?:[^"\\\x00-\x1f]|\\(?:["\\/bfnrt]|u[0-9a-fA-F]{4}))*"'
        $member = '"(?<key>[A-Za-z][A-Za-z0-9]*)"' + $ws + ':' + $ws + '(?<value>true|false|' + $quoted + ')'
        $pattern = '\A' + $ws + '\{' + $ws + '(?:' + $member + '(?:' + $ws + ',' + $ws + $member + ')*)?' + $ws + '\}' + $ws + '\z'
        $match = [regex]::Match($text, $pattern, [Text.RegularExpressions.RegexOptions]::CultureInvariant, [TimeSpan]::FromSeconds(1))
        if (!$match.Success) { throw '记录格式无法明确解析。' }
        $keys = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        $names = $match.Groups['key'].Captures
        $values = $match.Groups['value'].Captures
        for ($i = 0; $i -lt $names.Count; $i++) {
            $name = $names[$i].Value
            $value = $values[$i].Value
            if (!$keys.Add($name)) { throw "记录包含重复字段：$name。" }
            if ($name -ieq 'quiet' -or $name -ieq 'autoPlayBanner') {
                if ($value -cne 'false') { throw "$name 不是明确的 false。" }
            } elseif ($name -iin @('taskbarHidden', 'autoHide', 'quietPriority') -and $value -cnotin @('true', 'false')) {
                throw "$name 不是布尔值。"
            } elseif ($name -ieq 'quietRestore' -and !$value.StartsWith('"')) {
                throw 'quietRestore 不是字符串。'
            }
        }
        [pscustomobject]@{ Bytes = $bytes }
    } catch {
        throw "无法安全退出正在运行的 Atrium：$statePath。$($_.Exception.Message) 请先单独处理旧版运行状态，再重试安装。"
    }
}

function Get-AtriumRelatedProcesses {
    param([string]$InstallDirectory)
    $processNames = @('Atrium.exe', 'Atrium.Settings.exe', 'AtriumIndexer.exe', 'Atrium.Indexer.exe', 'AtriumGuard.exe', 'Atrium.Guard.exe')
    try {
        $sessionId = [Diagnostics.Process]::GetCurrentProcess().SessionId
        $userSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $snapshot = @(Get-CimInstance -ClassName Win32_Process -Property Name, ProcessId, ExecutablePath, CommandLine, SessionId, CreationDate -OperationTimeoutSec 10 -ErrorAction Stop)
        foreach ($process in $snapshot) {
            $path = [string]$process.ExecutablePath
            $name = [string]$process.Name
            if ($name -notin $processNames -and (!$path -or !(Test-AtriumSameOrChildPath $path $InstallDirectory))) { continue }
            $role = 'Unknown'
            $coreId = 0
            if ($name -ieq 'Atrium.Settings.exe') { $role = 'Settings' }
            if ($name -iin @('AtriumIndexer.exe', 'Atrium.Indexer.exe')) { $role = 'Indexer' }
            if ($name -ieq 'Atrium.exe' -and $path -and $process.CommandLine -and $process.CreationDate -and $process.SessionId -eq $sessionId) {
                if ($path.Equals([IO.Path]::Combine($InstallDirectory, 'Atrium.exe'), [StringComparison]::OrdinalIgnoreCase)) {
                    $owner = Invoke-CimMethod -InputObject $process -MethodName GetOwnerSid -OperationTimeoutSec 10 -ErrorAction Stop
                    if ($owner.ReturnValue -eq 0 -and $owner.Sid -eq $userSid) {
                        $arguments = [AtriumSetup.UpgradeNative]::SplitCommandLine($process.CommandLine)
                        $options = @($arguments | Select-Object -Skip 1)
                        if ('--development' -notin $options -and '--data-dir' -notin $options) {
                            if ($arguments.Count -ge 3 -and $arguments[1] -ceq '--guard' -and
                                [int]::TryParse($arguments[2], [ref]$coreId) -and $coreId -gt 0) {
                                $role = 'Guard'
                            } elseif ('--desktop-agent' -in $options) {
                                $role = 'DesktopAgent'
                            } elseif (@($options | Where-Object { $_ -in @('--guard', '--exit', '--uninstall') }).Count -eq 0) {
                                $role = 'Core'
                            }
                        }
                    }
                }
            }
            [pscustomobject]@{
                Id = [int]$process.ProcessId; Name = $name; Path = $path; Role = $role
                CoreId = $coreId; Started = $process.CreationDate
            }
        }
    } catch {
        throw "无法核验 Atrium 相关进程，请单独处理运行中的程序后重试：$($_.Exception.Message)"
    }
}

function Get-AtriumCoreForExit {
    param([object[]]$Processes, [string]$CorePath)
    if (!$Processes.Count) { return }
    $cores = @($Processes | Where-Object Role -eq 'Core')
    $guards = @($Processes | Where-Object Role -eq 'Guard')
    if ($cores.Count -eq 1 -and $guards.Count -le 1 -and
        $Processes.Count -eq ($cores.Count + $guards.Count) -and
        $cores[0].Name -ieq 'Atrium.exe' -and ([string]$cores[0].Path).Equals($CorePath, [StringComparison]::OrdinalIgnoreCase) -and $cores[0].Id -gt 0) {
        if ($guards.Count -eq 0 -or ($guards[0].Id -gt 0 -and $guards[0].Id -ne $cores[0].Id -and
            $guards[0].Name -ieq 'Atrium.exe' -and ([string]$guards[0].Path).Equals($CorePath, [StringComparison]::OrdinalIgnoreCase) -and
            $guards[0].PSObject.Properties['CoreId'] -and $guards[0].CoreId -eq $cores[0].Id)) {
            return $cores[0]
        }
    }
    $details = ($Processes | ForEach-Object {
        "{0}/{1}（PID {2}，{3}）" -f $_.Name, $_.Role, $_.Id, $(if ($_.Path) { $_.Path } else { '路径未知' })
    }) -join '；'
    throw "检测到其他安装、无法核验的进程或独立运行的设置、索引器、守护进程。请单独处理这些进程后重试：$details"
}

function Invoke-AtriumCoreExit {
    param($Core, [string]$CorePath, [string]$ExpectedSha256, [string]$DataDirectory, [byte[]]$ExpectedRecord)
    $install = [IO.Path]::GetDirectoryName($CorePath)
    $null = Get-AtriumCheckedDirectory $install
    if ([AtriumSetup.UpgradeNative]::AttributesOrMissing([IO.Path]::Combine($install, 'development.txt')) -ne -1) {
        throw '无法安全退出开发模式的 Atrium，请先单独处理该实例。'
    }
    Assert-AtriumRegularFile $CorePath
    $image = [IO.File]::Open($CorePath, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    $runningProcesses = [Collections.Generic.List[Diagnostics.Process]]::new()
    $runningCore = $null
    try {
        $hash = (Get-FileHash -InputStream $image -Algorithm SHA256 -ErrorAction Stop).Hash
        if ($hash -ne $ExpectedSha256) { throw 'Atrium.exe 在验证后发生变化。' }
        $snapshot = @(Get-AtriumRelatedProcesses $install)
        $current = Get-AtriumCoreForExit -Processes $snapshot -CorePath $CorePath
        if (!$current -or $current.Id -ne $Core.Id -or $current.Started -ne $Core.Started) { throw 'Atrium 核心在验证后发生变化。' }
        foreach ($entry in $snapshot) {
            $running = [Diagnostics.Process]::GetProcessById($entry.Id)
            $runningProcesses.Add($running)
            if ($running.HasExited -or ![AtriumSetup.UpgradeNative]::IsRunningImage($running.SafeHandle, $image.SafeFileHandle) -or
                [Math]::Abs(($running.StartTime.ToUniversalTime() - $entry.Started.ToUniversalTime()).TotalMilliseconds) -gt 1) {
                throw "无法确认正在运行的 Atrium 映像是已核验的文件（PID $($entry.Id)）。"
            }
            if ($entry.Role -eq 'Core') { $runningCore = $running }
        }
        if (![Collections.StructuralComparisons]::StructuralEqualityComparer.Equals((Read-AtriumExitRecord $DataDirectory).Bytes, $ExpectedRecord)) {
            throw 'system.json 在请求退出前发生变化，没有请求旧版退出。'
        }
        $launcher = [Diagnostics.ProcessStartInfo]::new($CorePath, '--exit')
        $launcher.UseShellExecute = $false
        $launcher.CreateNoWindow = $true
        $launcher.WorkingDirectory = $install
        $exitProcess = [Diagnostics.Process]::Start($launcher)
        try {
            if (!$exitProcess.WaitForExit(20000) -or $exitProcess.ExitCode -ne 0) {
                throw 'Atrium 未能正常退出，请单独处理正在运行的 Atrium 后重试。'
            }
        } finally { $exitProcess.Dispose() }
        if (!$runningCore.HasExited -or $runningCore.ExitCode -ne 0) {
            throw '旧版 Atrium 核心未成功退出，请单独处理后重试。'
        }
    } finally {
        foreach ($running in $runningProcesses) { $running.Dispose() }
        $image.Dispose()
    }
}

function Get-AtriumTreeEntries {
    param([string]$Directory)
    $pending = [Collections.Generic.Stack[IO.DirectoryInfo]]::new()
    $pending.Push([IO.DirectoryInfo]::new($Directory))
    while ($pending.Count -gt 0) {
        $current = $pending.Pop()
        $attributes = [AtriumSetup.UpgradeNative]::AttributesOrMissing($current.FullName)
        if ($attributes -eq -1 -or ($attributes -band 0x410) -ne 0x10) { throw "无法验证普通文件夹：$($current.FullName)" }
        foreach ($entry in $current.EnumerateFileSystemInfos()) {
            if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "发现链接，无法安全继续：$($entry.FullName)" }
            $entry
            if ($entry -is [IO.DirectoryInfo]) { $pending.Push($entry) }
        }
    }
}

function Assert-AtriumDataReadable {
    param([string]$Directory)
    try {
        # The running Core keeps its log open for append. This check allows writers;
        # the full backup acquires read-only sharing after the Core is gone.
        $sharing = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
        foreach ($entry in @(Get-AtriumTreeEntries $Directory)) {
            if ($entry -is [IO.FileInfo]) {
                $null = Get-AtriumCheckedDirectory ([IO.Path]::GetDirectoryName($entry.FullName))
                Assert-AtriumRegularFile $entry.FullName
                [IO.File]::Open($entry.FullName, [IO.FileMode]::Open, [IO.FileAccess]::Read, $sharing).Dispose()
            }
        }
    } catch {
        throw "无法读取 Atrium 数据，未请求退出。请处理占用或链接后重试：$($_.Exception.Message)"
    }
}

function Assert-AtriumNoRelatedProcesses {
    param([object[]]$Processes)
    if ($Processes.Count -eq 0) { return }
    $names = ($Processes | ForEach-Object { "$($_.Name)/$($_.Role)（PID $($_.Id)）" }) -join '；'
    throw "仍有 Atrium 相关进程在运行。请单独处理这些进程后重试：$names"
}

function Backup-AtriumData {
    param([string]$Source, [string]$Destination)
    $partial = $Destination + '.incomplete'
    $files = [Collections.Generic.List[IO.FileStream]]::new()
    $created = $false
    try {
        [AtriumSetup.UpgradeNative]::CreateNewDirectory($partial)
        $created = $true
        $entries = @(Get-AtriumTreeEntries $Source)
        $names = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        foreach ($entry in $entries) {
            $relative = $entry.FullName.Substring($Source.Length + 1)
            $null = $names.Add($relative)
            $copy = [IO.Path]::Combine($partial, $relative)
            if ($entry -is [IO.DirectoryInfo]) {
                [AtriumSetup.UpgradeNative]::CreateNewDirectory($copy)
            } else {
                $null = Get-AtriumCheckedDirectory ([IO.Path]::GetDirectoryName($entry.FullName))
                Assert-AtriumRegularFile $entry.FullName
                # Deny writers until the complete snapshot is verified; never follow or copy links.
                $files.Add([IO.File]::Open($entry.FullName, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read))
                [IO.File]::Copy($entry.FullName, $copy, $false)
            }
        }
        $actual = @(Get-AtriumTreeEntries $Source)
        if ($actual.Count -ne $entries.Count) { throw '备份期间数据目录发生变化。' }
        foreach ($entry in $actual) {
            if (!$names.Remove($entry.FullName.Substring($Source.Length + 1))) { throw '备份期间数据目录发生变化。' }
        }
        [AtriumSetup.UpgradeNative]::RenameNoReplace($partial, $Destination)
    } catch {
        $where = if ($created) { " 未完成的副本：$partial。" } else { '' }
        throw "无法完整备份 Atrium 数据，未移动旧安装目录。$where $($_.Exception.Message)"
    } finally {
        foreach ($file in $files) { $file.Dispose() }
    }
}

function Invoke-AtriumUpgrade {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$InstallDirectory,
        [Parameter(Mandatory)][string]$StagingDirectory,
        [Parameter(Mandatory)][string]$DataDirectory,
        [scriptblock]$GetProcesses = { param($Directory) Get-AtriumRelatedProcesses $Directory },
        [scriptblock]$ExitCore,
        [ValidatePattern('\A[0-9a-fA-F]{64}\z')][string]$ExpectedPayloadSha256
    )

    Initialize-AtriumUpgradeNative
    $install = (Get-AtriumCheckedDirectory $InstallDirectory).Path
    $stage = (Get-AtriumCheckedDirectory $StagingDirectory).Path
    $data = Get-AtriumCheckedDirectory $DataDirectory -AllowMissing
    $parent = [IO.Path]::GetDirectoryName($install)
    if ($install.Equals($stage, [StringComparison]::OrdinalIgnoreCase) -or
        !$parent.Equals([IO.Path]::GetDirectoryName($stage), [StringComparison]::Ordinal)) {
        throw '新安装文件必须位于与旧安装同一父目录的独立文件夹。'
    }
    foreach ($root in @($install, $stage)) {
        if ((Test-AtriumSameOrChildPath $data.Path $root) -or (Test-AtriumSameOrChildPath $root $data.Path)) {
            throw '安装、解包和 Atrium 数据目录不能互相包含。'
        }
    }
    $null = Get-AtriumTreeEntries $install
    $null = Get-AtriumTreeEntries $stage
    $oldSha256 = Get-AtriumPackageCoreHash $install '旧安装'
    $stageSha256 = Get-AtriumPackageCoreHash $stage '新安装包'
    if ($ExpectedPayloadSha256 -and $stageSha256 -ne $ExpectedPayloadSha256) {
        throw '新安装包的 Atrium.exe 与此安装程序核验的正式版本不符。'
    }
    if ([AtriumSetup.UpgradeNative]::AttributesOrMissing([IO.Path]::Combine($stage, 'development.txt')) -ne -1) {
        throw '安装包不能包含 development.txt。'
    }

    $corePath = [IO.Path]::Combine($install, 'Atrium.exe')
    $core = Get-AtriumCoreForExit -Processes @(& $GetProcesses $install) -CorePath $corePath
    if ($core) {
        $reviewedOld = '8b8f78b24d8806435a0cf757fc1a555e213053125e9a467d9b6174b1b6d756b0'
        if ($oldSha256 -ne $reviewedOld -and $oldSha256 -ne $stageSha256) {
            throw '正在运行的 Atrium.exe 不属于已审查的版本。请单独处理旧版运行状态，再重试安装。'
        }
        if ([AtriumSetup.UpgradeNative]::AttributesOrMissing([IO.Path]::Combine($install, 'development.txt')) -ne -1) {
            throw '无法安全退出开发模式的 Atrium，请先单独处理该实例。'
        }
        $safeRecord = Read-AtriumExitRecord $data.Path
    }

    $stamp = [DateTime]::Now.ToString('yyyyMMdd-HHmmss-fff', [Globalization.CultureInfo]::InvariantCulture)
    $suffix = $stamp + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 12)
    $oldBackup = "$install.backup-$suffix"
    $dataBackup = $null
    $originalSystemBackup = $null
    $movedOld = $false
    try {
        if ($core) {
            Assert-AtriumDataReadable $data.Path
            $candidate = "$($data.Path).system-before-exit-$suffix.json"
            $partial = $candidate + '.incomplete'
            $sidecar = [IO.File]::Open($partial, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
            try {
                try {
                    $sidecar.Write($safeRecord.Bytes, 0, $safeRecord.Bytes.Length)
                    $sidecar.Flush($true)
                } finally { $sidecar.Dispose() }
                [AtriumSetup.UpgradeNative]::RenameNoReplace($partial, $candidate)
                $originalSystemBackup = $candidate
            } catch {
                throw "无法保存退出前的状态备份。未发布的副本：$partial。$($_.Exception.Message)"
            }

            $now = Get-AtriumCoreForExit -Processes @(& $GetProcesses $install) -CorePath $corePath
            if (!$now -or $now.Id -ne $core.Id -or
                ($core.PSObject.Properties['Started'] -and (!$now.PSObject.Properties['Started'] -or $now.Started -ne $core.Started))) {
                throw 'Atrium 核心在备份期间发生变化，没有请求旧版退出。'
            }
            if (![Collections.StructuralComparisons]::StructuralEqualityComparer.Equals((Read-AtriumExitRecord $data.Path).Bytes, $safeRecord.Bytes)) {
                throw 'system.json 在备份期间发生变化，没有请求旧版退出。'
            }
            if ($ExitCore) {
                $null = & $ExitCore $core $corePath $oldSha256
            } else {
                Invoke-AtriumCoreExit -Core $core -CorePath $corePath -ExpectedSha256 $oldSha256 -DataDirectory $data.Path -ExpectedRecord $safeRecord.Bytes
            }
            Assert-AtriumNoRelatedProcesses -Processes @(& $GetProcesses $install)
        }
        $checkedData = Get-AtriumCheckedDirectory $data.Path -AllowMissing
        if (!$checkedData.Path.Equals($data.Path, [StringComparison]::Ordinal) -or ($data.Exists -and !$checkedData.Exists)) {
            throw 'Atrium 数据目录在升级过程中发生变化。'
        }
        if ($checkedData.Exists) {
            $candidate = "$($data.Path).data-backup-$suffix"
            Backup-AtriumData -Source $data.Path -Destination $candidate
            $dataBackup = $candidate
        }
        if (!(Get-AtriumCheckedDirectory $install).Path.Equals($install, [StringComparison]::Ordinal) -or
            !(Get-AtriumCheckedDirectory $stage).Path.Equals($stage, [StringComparison]::Ordinal)) {
            throw '安装目录或解包目录在升级过程中发生变化。'
        }
        $null = Get-AtriumTreeEntries $install
        $null = Get-AtriumTreeEntries $stage
        if ((Get-AtriumPackageCoreHash $install '旧安装') -ne $oldSha256 -or
            (Get-AtriumPackageCoreHash $stage '新安装包') -ne $stageSha256 -or
            [AtriumSetup.UpgradeNative]::AttributesOrMissing([IO.Path]::Combine($stage, 'development.txt')) -ne -1) {
            throw '安装目录或解包目录在升级过程中发生变化。'
        }
        if (!$dataBackup -and (Get-AtriumCheckedDirectory $data.Path -AllowMissing).Exists) {
            throw '升级期间出现新的 Atrium 数据，未备份。请重试。'
        }
        Assert-AtriumNoRelatedProcesses -Processes @(& $GetProcesses $install)
        [AtriumSetup.UpgradeNative]::RenameNoReplace($install, $oldBackup)
        $movedOld = $true
        [AtriumSetup.UpgradeNative]::RenameNoReplace($stage, $install)
    } catch {
        $reason = $_.Exception.Message
        $dataNote = if ($dataBackup) { " 数据备份：$dataBackup。" } else { '' }
        if ($originalSystemBackup) { $dataNote += " 退出前的状态备份：$originalSystemBackup。" }
        if ($movedOld) {
            try {
                [AtriumSetup.UpgradeNative]::RenameNoReplace($oldBackup, $install)
            } catch {
                throw "发布新版本失败，原位置无法恢复。旧安装完整保留在：$oldBackup。请先处理原位置 $install，再将备份移回。$dataNote 发布错误：$reason 还原错误：$($_.Exception.Message)"
            }
            throw "发布新版本失败，旧安装已还原。$dataNote $reason"
        }
        throw "未更换旧安装目录。$dataNote $reason"
    }
    [pscustomobject]@{ OldBackupPath = $oldBackup; DataBackupPath = $dataBackup; OriginalSystemRecordBackupPath = $originalSystemBackup }
}

function Invoke-AtriumUpgradeEntry {
    param([scriptblock]$Transaction, [string]$ResultPath)

    try {
        [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
        [Console]::WriteLine('stage=transaction-started')
        $null = & $Transaction
        [Console]::WriteLine('stage=transaction-completed')
        return 0
    } catch {
        $message = 'Atrium 升级失败：' + ($_.Exception.Message -replace '[\r\n\u0085\u2028\u2029]+', ' ')
        [Console]::Error.WriteLine('stage=transaction-failed')
        [Console]::Error.WriteLine($message)
        try {
            # The installer reads this file from its private extraction directory.
            # Reporting must still work when Add-Type did not initialize the Win32 layer.
            $expectedResult = Join-Path $PSScriptRoot 'upgrade-result.txt'
            if ($ResultPath -ine $expectedResult) { throw '结果文件必须位于脚本目录。' }
            $stream = [IO.File]::Open($expectedResult, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
            try {
                $writer = [IO.StreamWriter]::new($stream, [Text.Encoding]::Unicode)
                try { $writer.WriteLine($message) } finally { $writer.Dispose() }
            } finally { $stream.Dispose() }
        } catch {
            [Console]::Error.WriteLine('stage=result-write-failed: ' + $_.Exception.Message)
        }
        return 1
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    exit (Invoke-AtriumUpgradeEntry -ResultPath $ResultFile -Transaction {
        if (!$InstallDirectory -or !$StagingDirectory) { throw '缺少安装目录或解包目录参数。' }
        $dataDirectoryPath = [Environment]::GetFolderPath([Environment+SpecialFolder]::LocalApplicationData)
        if (!$dataDirectoryPath) { throw '无法确定当前用户的本地应用数据目录。' }
        $payloadSha256 = 'ff546ece435fb3df9ac44c54d5d3e87ad1d5970ac25b128668990db40be28a91'
        Invoke-AtriumUpgrade -InstallDirectory $InstallDirectory -StagingDirectory $StagingDirectory `
            -DataDirectory ([IO.Path]::Combine($dataDirectoryPath, 'Atrium')) -ExpectedPayloadSha256 $payloadSha256
    })
}
