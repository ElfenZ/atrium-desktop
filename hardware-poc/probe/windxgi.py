"""Read-only DXGI adapter enumeration (name, LUID, VRAM capacity).

Uses dxgi.dll through ctypes. Only CreateDXGIFactory1 -> EnumAdapters1 ->
IDXGIAdapter1::GetDesc1 are called. No D3D device is created, nothing is
rendered, no adapter is selected for work, and no budget-change notification
is registered (that would mutate state).
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes


class GUID(ctypes.Structure):
    _fields_ = [
        ("Data1", wintypes.DWORD),
        ("Data2", wintypes.WORD),
        ("Data3", wintypes.WORD),
        ("Data4", ctypes.c_ubyte * 8),
    ]

    @classmethod
    def parse(cls, s: str) -> "GUID":
        b = bytes.fromhex(s.strip("{}").replace("-", ""))
        g = cls()
        # Data1/2/3 are written in textual (big-endian) grouping.
        g.Data1 = int.from_bytes(b[0:4], "big")
        g.Data2 = int.from_bytes(b[4:6], "big")
        g.Data3 = int.from_bytes(b[6:8], "big")
        for i in range(8):
            g.Data4[i] = b[8 + i]
        return g


IID_IDXGIFactory1 = GUID.parse("770aae78-f26f-4dba-a829-253c83d1b387")
DXGI_ERROR_NOT_FOUND = 0x887A0002
DXGI_ADAPTER_FLAG_SOFTWARE = 0x2


class LUID(ctypes.Structure):
    _fields_ = [("LowPart", wintypes.DWORD), ("HighPart", wintypes.LONG)]

    def counter_suffix(self) -> str:
        """Suffix as used by the PDH 'GPU Adapter Memory' instance names."""
        return f"luid_0x{self.HighPart & 0xFFFFFFFF:08x}_0x{self.LowPart:08x}"

    def as_dict(self) -> dict:
        return {
            "low": f"0x{self.LowPart:08x}",
            "high": f"0x{self.HighPart & 0xFFFFFFFF:08x}",
            "pdh_suffix": self.counter_suffix(),
        }


class DXGI_ADAPTER_DESC1(ctypes.Structure):
    _fields_ = [
        ("Description", wintypes.WCHAR * 128),
        ("VendorId", wintypes.UINT),
        ("DeviceId", wintypes.UINT),
        ("SubSysId", wintypes.UINT),
        ("Revision", wintypes.UINT),
        ("DedicatedVideoMemory", ctypes.c_size_t),
        ("DedicatedSystemMemory", ctypes.c_size_t),
        ("SharedSystemMemory", ctypes.c_size_t),
        ("AdapterLuid", LUID),
        ("Flags", wintypes.UINT),
    ]


def _vtable(this: int, index: int, proto):
    table = ctypes.cast(this, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
    return proto(table[index])


def _release(this: int) -> None:
    fn = _vtable(this, 2, ctypes.WINFUNCTYPE(wintypes.ULONG, ctypes.c_void_p))
    fn(this)


def enumerate_adapters() -> dict:
    """Return {'ok': bool, 'adapters': [...], 'error': str|None}."""
    result: dict = {"ok": False, "adapters": [], "error": None}
    try:
        dxgi = ctypes.WinDLL("dxgi.dll")
    except OSError as exc:  # pragma: no cover - dxgi is always present on Win10+
        result["error"] = f"dxgi.dll load failed: {exc}"
        return result

    factory = ctypes.c_void_p()
    create = dxgi.CreateDXGIFactory1
    create.argtypes = [ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p)]
    create.restype = ctypes.c_long
    hr = create(ctypes.byref(IID_IDXGIFactory1), ctypes.byref(factory))
    if hr != 0 or not factory.value:
        result["error"] = f"CreateDXGIFactory1 hr=0x{hr & 0xFFFFFFFF:08X}"
        return result

    # IDXGIFactory1::EnumAdapters1 -> vtable slot 12
    enum_fn = _vtable(
        factory.value,
        12,
        ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p)),
    )
    try:
        index = 0
        while True:
            adapter = ctypes.c_void_p()
            hr = enum_fn(factory.value, index, ctypes.byref(adapter))
            if hr & 0xFFFFFFFF == DXGI_ERROR_NOT_FOUND:
                break
            if hr != 0 or not adapter.value:
                result["error"] = f"EnumAdapters1({index}) hr=0x{hr & 0xFFFFFFFF:08X}"
                break
            try:
                # IDXGIAdapter1::GetDesc1 -> vtable slot 10
                get_desc1 = _vtable(
                    adapter.value,
                    10,
                    ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, ctypes.POINTER(DXGI_ADAPTER_DESC1)),
                )
                desc = DXGI_ADAPTER_DESC1()
                hr = get_desc1(adapter.value, ctypes.byref(desc))
                entry: dict = {"index": index}
                if hr == 0:
                    entry.update(
                        {
                            "name": desc.Description,
                            "vendor_id": f"0x{desc.VendorId:04X}",
                            "device_id": f"0x{desc.DeviceId:04X}",
                            "subsys_id": f"0x{desc.SubSysId:08X}",
                            "revision": desc.Revision,
                            "dedicated_video_memory_bytes": desc.DedicatedVideoMemory,
                            "dedicated_system_memory_bytes": desc.DedicatedSystemMemory,
                            "shared_system_memory_bytes": desc.SharedSystemMemory,
                            "luid": desc.AdapterLuid.as_dict(),
                            "flags": desc.Flags,
                            "software_adapter": bool(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE),
                        }
                    )
                else:
                    entry["desc_error"] = f"GetDesc1 hr=0x{hr & 0xFFFFFFFF:08X}"
                result["adapters"].append(entry)
            finally:
                _release(adapter.value)
            index += 1
        result["ok"] = result["error"] is None
    finally:
        _release(factory.value)
    return result
