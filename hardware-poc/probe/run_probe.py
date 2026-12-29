"""One bounded P0 capture. Prints JSON; redirect only inside hardware-poc."""
from datetime import datetime
import json
import time

import wincaps
from winpdh import Query, status_name

COUNTERS = {
    "zone_dK": r"\Thermal Zone Information(*)\High Precision Temperature",
    "zone_K": r"\Thermal Zone Information(*)\Temperature",
    "package_power_pdh": r"\Energy Meter(RAPL_Package0_PKG)\Power",
    "package_time_pdh": r"\Energy Meter(RAPL_Package0_PKG)\Time",
    "energy_domains_pdh": r"\Energy Meter(*)\Energy",
    "power_meter_raw": r"\Power Meter(*)\Power",
    "power_meter_budget_raw": r"\Power Meter(*)\Power Budget",
    "disk_read_Bps": r"\PhysicalDisk(_Total)\Disk Read Bytes/sec",
    "disk_write_Bps": r"\PhysicalDisk(_Total)\Disk Write Bytes/sec",
    "adapter_dedicated_B": r"\GPU Adapter Memory(*)\Dedicated Usage",
    "adapter_shared_B": r"\GPU Adapter Memory(*)\Shared Usage",
}


def now():
    return datetime.now().astimezone().isoformat(timespec="milliseconds")


def main():
    capture = {"started": now(), "capabilities": wincaps.collect(),
               "counter_paths": COUNTERS, "samples": []}
    with Query() as query:
        counters = {key: query.add(path) for key, path in COUNTERS.items()}
        capture["add_status"] = {key: counter.add_status_name for key, counter in counters.items()}
        # Most rates need two reads; retain the warm-up to verify this behavior.
        for index in range(9):
            if index:
                time.sleep(2)
            start = time.perf_counter()
            result = query.collect()
            values = {key: [r.as_dict() for r in counter.read()]
                      for key, counter in counters.items()} if result == 0 else {}
            capture["samples"].append({"at": now(), "warmup": index == 0,
                                       "collect_status": status_name(result), "values": values,
                                       "elapsed_ms": round((time.perf_counter() - start) * 1000, 2)})
    print(json.dumps(capture, ensure_ascii=True, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
