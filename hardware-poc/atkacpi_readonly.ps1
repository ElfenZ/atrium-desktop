# Read-only probe: open ATKACPI as non-admin and query DSTS only (no DEVS/INIT/WDOG).
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class Atk {
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
  public static extern IntPtr CreateFile(string n, uint a, uint s, IntPtr sa, uint d, uint f, IntPtr t);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool DeviceIoControl(IntPtr h, uint c, byte[] i, uint il, byte[] o, uint ol, ref uint r, IntPtr ov);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
"admin=$admin"
$h = [Atk]::CreateFile('\\.\ATKACPI', ([uint32]3221225472), 3, [IntPtr]::Zero, 3, 0x80, [IntPtr]::Zero)
if ($h -eq [IntPtr](-1)) { "open=FAILED win32=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 1 }
"open=OK"
function Dsts([uint32]$dev) {
  $in = New-Object byte[] 16
  [BitConverter]::GetBytes([uint32]0x53545344).CopyTo($in,0)
  [BitConverter]::GetBytes([uint32]8).CopyTo($in,4)
  [BitConverter]::GetBytes($dev).CopyTo($in,8)
  $out = New-Object byte[] 16; $ret = [uint32]0
  $ok = [Atk]::DeviceIoControl($h, 0x0022240C, $in, 16, $out, 16, [ref]$ret, [IntPtr]::Zero)
  if (-not $ok) { return $null }
  [BitConverter]::ToInt32($out,0) - 65536
}
foreach ($p in @(@('Temp_CPU',0x00120094),@('Temp_GPU',0x00120097),@('CPU_Fan',0x00110013),@('GPU_Fan',0x00110014),@('Mid_Fan',0x00110031))) {
  $v = Dsts ([uint32]$p[1]); "$($p[0]) raw=$v"
}
[void][Atk]::CloseHandle($h)
