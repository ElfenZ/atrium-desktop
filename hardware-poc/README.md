# hardware-poc: 普通权限硬件读数结论

环境：非管理员会话，本机华硕笔记本，AMD 集显，无 NVIDIA。样本见 `samples.json`，探测脚本见 `probe/run_probe.py` 和 `atkacpi_readonly.ps1`。

| 指标 | 来源 | 普通权限 | 结论 |
|---|---|---|---|
| CPU 封装功耗 | Perflib `Energy Meter` Power（mW） | 可读 | 12.94–16.04 W；与 Energy（pWh）差分的偏差小于 0.01 W |
| 磁盘读写 | Perflib 物理磁盘 | 可读 | 可用 |
| GPU 显存 | DXGI/Perflib | 可读 | 专用与共享均可用 |
| ACPI 热区 `\_TZ.THRM` | Thermal Zone Information | 可读 | 65–67 °C，是整机热区，不是 CPU 核心温度 |
| `Win32_Fan` / ACPI 风扇设备 | WMI | 0 个设备 | 系统不暴露风扇 |
| `MSAcpi_ThermalZoneTemperature` | WMI | 拒绝访问 | 不可用 |
| CPU 温度 | `\\.\ATKACPI` DSTS `0x00120094` | 可读 | 64 °C |
| GPU 温度 | DSTS `0x00120097` | 可读 | 54 °C |
| CPU 风扇 | DSTS `0x00110013` | 可读 | 原始值 59，单位 100 RPM，即约 5900 RPM |
| GPU 风扇 | DSTS `0x00110014` | 可读 | 原始值 32，约 3200 RPM |
| 中置风扇 | DSTS `0x00110031` | 调用失败 | 本机无此风扇 |
| GPU 功耗 | `atiadlxx.dll` PMLog（G-Helper 同法） | 可读 | Radeon 集显 GFX 18–20 W；整颗 APU 的 ASIC 读数为 24 W |

## 华硕 ATKACPI 读法（参照 G-Helper）

- 设备 `\\.\ATKACPI`，`CreateFile` 读写共享，普通权限能打开。
- `DeviceIoControl` 控制码 `0x0022240C`，输入 `[DSTS=0x53545344][len=8][deviceId][0]`，输出前 4 字节减 65536 为读数。
- 只用 DSTS 做查询。`DEVS`、`INIT`、`WDOG` 会改设置，Atrium 不调用。
- 风扇有效范围按 G-Helper：低 16 位大于 120 或读失败视为无效。
- 与 G-Helper 同时读取互不影响（共享打开，只读）。

## AMD GPU 功耗只读验证

`pwsh -NoProfile -File ./adl_pmlog_readonly.ps1`：普通权限下，从 System32 加载随 AMD 驱动安装的 `atiadlxx.dll`。本机 AMD Radeon(TM) Graphics 被 ADL 枚举为 5 个逻辑索引，均标为集显；查询返回 `pmlog=0`。一轮采样中，GFX（30）为 18–20 W，ASIC（23）为 24 W，SOC（17）为 1 W，Board（73）不支持。逻辑索引的读数不累加。

Atrium 对集显使用 GFX 功耗，避免把整颗 APU 或 SOC 功耗标成 GPU 功耗；独显依次查 ASIC、GFX、Board。DLL、导出函数、设备或正值读数缺失时，该项显示 `--`。验证只初始化和释放 ADL 查询上下文，不调用设置接口。

## NVIDIA GPU 与其他机器

Atrium 从 System32 或 NVIDIA 安装目录 `Program Files\NVIDIA Corporation\NVSMI` 动态加载驱动自带的 `nvml.dll`。NVML 补齐 ATKACPI 温度、风扇和 AMD ADL 功耗没有返回的 GPU 项，已有读数保持不变。多卡时优先选 NVML 枚举顺序里第一块显示活动的 NVIDIA GPU；所有卡都没有活动输出时，选第一块可访问的 NVIDIA GPU，适用于显示器接在集显上的混合显卡笔记本。所有 NVIDIA 读数来自同一块卡，并在提示中标出 `NVIDIA`，不和核显读数共用身份。

NVML 返回 GPU 核心温度、毫瓦功耗和风扇目标转速百分比。界面把功耗换算成 W；风扇保留 `%`，不换算成 RPM。驱动未提供相应读数时显示 `--`。本机没有 NVIDIA 设备，NVML 路径仅做了离线注入单测，没有实测读数。

非华硕机器仍可通过 AMD ADL 或 NVIDIA NVML 取得各自支持的 GPU 指标；没有 ATKACPI 时，CPU 温度和 CPU／中置风扇不会因此补齐。与 LiteMonitor 不同，Atrium 不安装额外硬件访问驱动，也不需要提权。
