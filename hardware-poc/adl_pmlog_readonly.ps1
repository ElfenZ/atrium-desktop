# Read AMD PMLog without setting any driver or power options (x64 PowerShell).
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class PmLogReadOnly {
    const string Dll = "atiadlxx.dll";
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate IntPtr Alloc(int size);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_Main_Control_Create(Alloc alloc, int connected, out IntPtr context);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_Main_Control_Destroy(IntPtr context);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_Adapter_NumberOfAdapters_Get(IntPtr context, out int count);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_Adapter_AdapterInfo_Get(IntPtr context, IntPtr info, int bytes);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_Adapter_ASICFamilyType_Get(IntPtr context, int index, out int family, out int valid);
    [DllImport(Dll), DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern int ADL2_New_QueryPMLogData_Get(IntPtr context, int index, IntPtr log);
    public static void Run() {
        Alloc alloc = Marshal.AllocCoTaskMem;
        int create = ADL2_Main_Control_Create(alloc, 1, out IntPtr context);
        Console.WriteLine("create={0}", create);
        if (create != 0) return;
        try {
            int getCount = ADL2_Adapter_NumberOfAdapters_Get(context, out int count);
            Console.WriteLine("count={0} rc={1}", count, getCount);
            if (getCount != 0 || count <= 0) return;
            const int entryBytes = 1572, logBytes = 2052;
            byte[] adapterData = new byte[count * entryBytes];
            byte[] logData = new byte[logBytes];
            for (int row = 0; row < count; ++row)
                BitConverter.GetBytes(entryBytes).CopyTo(adapterData, row * entryBytes);
            IntPtr adapter = Marshal.AllocCoTaskMem(adapterData.Length);
            IntPtr log = Marshal.AllocCoTaskMem(logBytes);
            try {
                Marshal.Copy(adapterData, 0, adapter, adapterData.Length);
                int info = ADL2_Adapter_AdapterInfo_Get(context, adapter, adapterData.Length);
                Console.WriteLine("info={0}", info);
                if (info != 0) return;
                for (int row = 0; row < count; ++row) {
                    IntPtr entry = adapter + row * entryBytes;
                    int index = Marshal.ReadInt32(entry, 4);
                    string name = Marshal.PtrToStringAnsi(entry + 280);
                    Marshal.Copy(logData, 0, log, logBytes);
                    Marshal.WriteInt32(log, logBytes);
                    int rc = ADL2_New_QueryPMLogData_Get(context, index, log);
                    int familyRc = ADL2_Adapter_ASICFamilyType_Get(context, index, out int family, out int valid);
                    Console.WriteLine("index={0} name={1} family=0x{2:X} valid=0x{3:X} familyRc={4} pmlog={5}", index, name, family, valid, familyRc, rc);
                    if (rc != 0) continue;
                    foreach (int id in new[]{23, 30, 17, 73})
                        Console.WriteLine("  sensor={0} supported={1} value={2}", id, Marshal.ReadInt32(log, 4 + id*8), Marshal.ReadInt32(log, 8 + id*8));
                }
            } finally {
                Marshal.FreeCoTaskMem(log);
                Marshal.FreeCoTaskMem(adapter);
            }
        } finally {
            ADL2_Main_Control_Destroy(context);
            GC.KeepAlive(alloc);
        }
    }
}
'@
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
"admin=$admin"
[PmLogReadOnly]::Run()
