using System.Runtime.InteropServices;

namespace Atrium.Settings;

public sealed partial class MainWindow
{
    // MIB_IF_ROW2 and MIB_IF_TABLE2 from netioapi.h. Stride includes every 64-bit counter.
    [StructLayout(LayoutKind.Sequential)]
    private unsafe struct MonitorInterfaceRow
    {
        public ulong Luid;
        public uint Index;
        public Guid InterfaceGuid;
        public fixed char Alias[257];
        public fixed char Description[257];
        public uint AddressLength;
        public fixed byte Addresses[64];
        public uint Mtu, Type, TunnelType, MediaType, PhysicalMediumType, Access, Direction;
        public byte Flags;
        public uint OperStatus, AdminStatus, MediaConnectState;
        public Guid NetworkGuid;
        public uint ConnectionType;
        public fixed ulong Counters[20];
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInterfaceTable
    {
        public uint Count;
        public MonitorInterfaceRow First;
    }

    [DllImport("iphlpapi.dll")] private static extern uint GetIfTable2(out IntPtr table);
    [DllImport("iphlpapi.dll")] private static extern void FreeMibTable(IntPtr table);

    private static unsafe List<string> ConnectedMonitorAdapters()
    {
        if (GetIfTable2(out nint table) != 0) return [];
        try
        {
            var data = (MonitorInterfaceTable*)table;
            var first = &data->First;
            var names = new List<string>();
            for (uint i = 0; i < data->Count; ++i)
            {
                var row = first + i;
                // Same connected physical-interface predicate as NetworkMonitor's capsule selection.
                if (row->OperStatus != 1 || row->MediaConnectState != 1 || (row->Flags & 3) != 1 ||
                    row->Type is 24 or 131 || row->PhysicalMediumType == 10)
                {
                    continue;
                }
                names.Add(new string(row->Alias[0] != '\0' ? row->Alias : row->Description));
            }
            return [.. names.Distinct().Order()];
        }
        finally { FreeMibTable(table); }
    }
}
