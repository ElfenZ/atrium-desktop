"""Minimal PDH (Performance Data Helper) wrapper built on ctypes only.

Read-only: opens performance counter queries, collects formatted values, closes
the query. No counter writes, no hardware access, no elevation.

Counter names are passed in English form and resolved through
PdhAddEnglishCounterW so that a localised Windows still accepts them.
"""

from __future__ import annotations

import ctypes
import math
from ctypes import wintypes

pdh = ctypes.WinDLL("pdh.dll")

PDH_FMT_DOUBLE = 0x00000200
PDH_FMT_NOCAP100 = 0x00008000

PDH_MORE_DATA = 0x800007D2
PDH_CSTATUS_VALID_DATA = 0x00000000
PDH_CSTATUS_NEW_DATA = 0x00000001
PDH_CSTATUS_NO_MACHINE = 0x800007D0
PDH_CSTATUS_NO_INSTANCE = 0x800007D1
PDH_CSTATUS_NO_OBJECT = 0xC0000BB8
PDH_CSTATUS_NO_COUNTER = 0xC0000BB9
PDH_CSTATUS_INVALID_DATA = 0xC0000BBA
PDH_INVALID_PATH = 0xC0000BC6
PDH_INVALID_HANDLE = 0xC0000BBC

STATUS_NAMES = {
    PDH_CSTATUS_VALID_DATA: "VALID_DATA",
    PDH_CSTATUS_NEW_DATA: "NEW_DATA",
    PDH_CSTATUS_NO_MACHINE: "NO_MACHINE",
    PDH_CSTATUS_NO_INSTANCE: "NO_INSTANCE",
    PDH_CSTATUS_NO_OBJECT: "NO_OBJECT",
    PDH_CSTATUS_NO_COUNTER: "NO_COUNTER",
    PDH_CSTATUS_INVALID_DATA: "INVALID_DATA",
    PDH_INVALID_PATH: "INVALID_PATH",
    PDH_INVALID_HANDLE: "INVALID_HANDLE",
}


class PDH_FMT_COUNTERVALUE(ctypes.Structure):
    _fields_ = [
        ("CStatus", wintypes.DWORD),
        ("_pad", wintypes.DWORD),
        ("doubleValue", ctypes.c_double),
    ]


class PDH_FMT_COUNTERVALUE_ITEM_W(ctypes.Structure):
    _fields_ = [
        ("szName", wintypes.LPWSTR),
        ("FmtValue", PDH_FMT_COUNTERVALUE),
    ]


_pdh_open_query = pdh.PdhOpenQueryW
_pdh_open_query.argtypes = [wintypes.LPCWSTR, ctypes.c_size_t, ctypes.POINTER(ctypes.c_void_p)]
_pdh_open_query.restype = wintypes.DWORD

_pdh_add_en = pdh.PdhAddEnglishCounterW
_pdh_add_en.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR, ctypes.c_size_t, ctypes.POINTER(ctypes.c_void_p)]
_pdh_add_en.restype = wintypes.DWORD

_pdh_collect = pdh.PdhCollectQueryData
_pdh_collect.argtypes = [ctypes.c_void_p]
_pdh_collect.restype = wintypes.DWORD

_pdh_get_array = pdh.PdhGetFormattedCounterArrayW
_pdh_get_array.argtypes = [
    ctypes.c_void_p,
    wintypes.DWORD,
    ctypes.POINTER(wintypes.DWORD),
    ctypes.POINTER(wintypes.DWORD),
    ctypes.c_void_p,
]
_pdh_get_array.restype = wintypes.DWORD

_pdh_get_single = pdh.PdhGetFormattedCounterValue
_pdh_get_single.argtypes = [
    ctypes.c_void_p,
    wintypes.DWORD,
    ctypes.POINTER(wintypes.DWORD),
    ctypes.POINTER(PDH_FMT_COUNTERVALUE),
]
_pdh_get_single.restype = wintypes.DWORD

_pdh_close = pdh.PdhCloseQuery
_pdh_close.argtypes = [ctypes.c_void_p]
_pdh_close.restype = wintypes.DWORD

_pdh_remove = pdh.PdhRemoveCounter
_pdh_remove.argtypes = [ctypes.c_void_p]
_pdh_remove.restype = wintypes.DWORD


PDH_MORE_DATA_DESC = 0x800007D2


class PDH_COUNTER_INFO_W(ctypes.Structure):
    _fields_ = [
        ("dwLength", wintypes.DWORD),
        ("dwType", wintypes.DWORD),
        ("CVersion", wintypes.DWORD),
        ("CStatus", wintypes.DWORD),
        ("lScale", wintypes.LONG),
        ("lDefaultScale", wintypes.LONG),
        ("dwUserData", ctypes.c_size_t),
        ("dwQueryUserData", ctypes.c_size_t),
        ("szFullPath", wintypes.LPWSTR),
        # union: either counter data or explain data; keep both readable as pointers
        ("pData", ctypes.c_void_p),
        ("szExplainText", wintypes.LPWSTR),
        ("DataBuffer", wintypes.DWORD * 1),
    ]


_pdh_get_info = pdh.PdhGetCounterInfoW
_pdh_get_info.argtypes = [ctypes.c_void_p, wintypes.BOOLEAN, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
_pdh_get_info.restype = wintypes.DWORD


def describe_counter(path: str) -> dict:
    """Return PDH's own metadata for a counter path (type, scale, explanation text).

    PDH gives the authoritative unit string for counters such as the thermal
    zone, which is how the temperature unit is established without guessing.
    """
    out = {"path": path, "ok": False}
    q = Query()
    try:
        c = q.add(path)
        if not c.ok:
            out["error"] = c.add_status_name
            return out
        size = wintypes.DWORD(0)
        rc = _pdh_get_info(c.handle, False, ctypes.byref(size), None)
        if rc != PDH_MORE_DATA_DESC:
            out["error"] = status_name(rc)
            return out
        buf = ctypes.create_string_buffer(size.value)
        rc = _pdh_get_info(c.handle, False, ctypes.byref(size), buf)
        if rc != 0:
            out["error"] = status_name(rc)
            return out
        info = ctypes.cast(buf, ctypes.POINTER(PDH_COUNTER_INFO_W)).contents
        out.update(
            {
                "ok": True,
                "type": info.dwType,
                "default_scale": info.lDefaultScale,
                "full_path": info.szFullPath,
                "explain_text": info.szExplainText,
            }
        )
    finally:
        q.close()
    return out


def status_name(code: int) -> str:
    return STATUS_NAMES.get(code, f"0x{code:08X}")


class Reading:
    __slots__ = ("instance", "value", "status", "status_name")

    def __init__(self, instance: str, value: float | None, status: int):
        self.instance = instance
        self.value = value
        self.status = status
        self.status_name = status_name(status)

    @property
    def valid(self) -> bool:
        return (self.status in (PDH_CSTATUS_VALID_DATA, PDH_CSTATUS_NEW_DATA)
                and self.value is not None and math.isfinite(self.value))

    def as_dict(self) -> dict:
        return {
            "instance": self.instance,
            "value": round(self.value, 6) if self.valid else None,
            "status": self.status_name,
            "valid": self.valid,
        }

    def __repr__(self) -> str:  # pragma: no cover - debugging helper
        return f"<Reading {self.instance}={self.value} {self.status_name}>"


class Counter:
    """One counter path inside an open query."""

    def __init__(self, query: "_Query", path: str):
        self.path = path
        self.handle = ctypes.c_void_p()
        rc = _pdh_add_en(query.handle, path, 0, ctypes.byref(self.handle))
        self.add_status = rc
        self.add_status_name = status_name(rc)
        self.ok = rc == 0
        if not self.ok:
            self.handle = ctypes.c_void_p()

    def _read_array(self, fmt: int = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100) -> list[Reading]:
        size = wintypes.DWORD(0)
        count = wintypes.DWORD(0)
        rc = _pdh_get_array(self.handle, fmt, ctypes.byref(size), ctypes.byref(count), None)
        if rc != PDH_MORE_DATA:
            return [Reading("", None, rc)]
        buf = ctypes.create_string_buffer(size.value)
        rc = _pdh_get_array(self.handle, fmt, ctypes.byref(size), ctypes.byref(count), buf)
        if rc != 0:
            return [Reading("", None, rc)]
        items = ctypes.cast(buf, ctypes.POINTER(PDH_FMT_COUNTERVALUE_ITEM_W))
        out: list[Reading] = []
        for i in range(count.value):
            item = items[i]
            name = item.szName or ""
            fv = item.FmtValue
            value = fv.doubleValue if fv.CStatus in (PDH_CSTATUS_VALID_DATA, PDH_CSTATUS_NEW_DATA) else None
            out.append(Reading(name, value, fv.CStatus))
        return out

    def read(self) -> list[Reading]:
        if not self.ok:
            return [Reading("", None, self.add_status)]
        return self._read_array()


class _Query:
    def __init__(self):
        self.handle = ctypes.c_void_p()
        rc = _pdh_open_query(None, 0, ctypes.byref(self.handle))
        if rc != 0:
            raise OSError(f"PdhOpenQueryW failed: {status_name(rc)}")
        self.counters: dict[str, Counter] = {}

    def add(self, path: str) -> Counter:
        c = Counter(self, path)
        self.counters[path] = c
        return c

    def collect(self) -> int:
        return _pdh_collect(self.handle)

    def close(self) -> None:
        if self.handle:
            _pdh_close(self.handle)
            self.handle = ctypes.c_void_p()


class Query(_Query):
    def __enter__(self) -> "Query":
        return self

    def __exit__(self, *exc) -> None:
        self.close()
