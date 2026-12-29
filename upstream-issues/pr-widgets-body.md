# PR 草稿：pr/widgets → Wynter-Yaxley:main

分支：`ElfenZ/atrium-desktop:pr/widgets`（commit `8ac3b5d`，基于 `upstream/main` `ba369ae`）
建议标题：`小组件自由摆放、总在最前与监控胶囊 / Free widget placement, always-on-top and the monitor capsule`

## What

**小组件自由摆放（替代网格吸附）**

- 小号 160×160、中号 336×160、大号 336×336，内边距 16、圆角 24；悬停下角出现弧形握把，拖动任一侧改变大小、对侧固定。位置按工作区顶部起的 DIP 偏移与 `widgetsOnRight` 选的一侧保存（`widgets.json` 新增 `placement: "free"`），旧网格单元从原 Windows 工作区换算迁移（`widget_placement.h`）。
- 拖动跟手、松手落在指针所在显示器；距邻居对齐线或 24 DIP 工作区留边 12 DIP 内吸附，贴近邻居或障碍时吸附到相隔 16 DIP；撞到障碍推到最近空位。工作区先还原 Atrium 自己的 AppBar 预留（`bar_edge.h` 的 `RestoreOwnAppBarStrip`、`MenuBarAppBar::RestoreWorkArea`、`Bar::RestoreAppBarWorkArea`）再扣除台前调度侧边。自动回流不改保存坐标；放不下整尺寸时隐藏、有空间再恢复；拖动/缩放/栏驱动的回流 240 ms Ease Out。
- 新增 `widgetAlwaysOnTop`（默认关）：小组件默认桌面层，置顶则逐屏判断，常驻且关闭 `barFullscreenHide` 时只避让独占全屏（`shell/displays.*` 的 `ExclusiveD3dInFront`）。

**监控胶囊**

- 新增 `monitorCapsule`（默认关）及一组 `monitorCapsule*` 设置：角落与两轴偏移、显示器范围（主屏/全部/指定，断连临时回主屏）、读数位掩码 `monitorCapsuleItems`（第 0–11 位保持原定义，新增 CPU 负载/频率、内存、GPU 负载，下载/上传默认关）、网卡与单位、字号/内边距/高度/布局/字色与阈值变色、自定义简称与单位、双行与行分隔、顺序。拖到屏边 12 DIP 内吸附、8 DIP 安全边距、Esc 取消；「恢复默认位置」复位。
- 读数来源：`shell/system_telemetry.*`（`SystemTelemetry`，PDH/DXGI/NVML 等只读采集，无有效读数显示 `--`）替换原 `shell/system_monitor.{cpp,h}` 的后台采样；菜单栏 `#sysmon` 悬停扩为磁盘总读写、GPU 显存合计、CPU 封装 0 RAPL 功耗。`network_monitor.*` 为胶囊增加固定网卡与稳定选路；`ui/monitor_capsule.*`、`monitor_capsule_layout.h`、`system_telemetry_text.h` 负责布局与文本。
- 胶囊跟随小组件解析后的材质（`MaterialSurface::MonitorCapsule = Widgets`），加入小组件图库，与「显示监控胶囊」同一开关；点击图库卡片把检查器切到胶囊完整配置（`MainWindow.MonitorCapsule.cs`、`WidgetsInspector.*`）；右键菜单含单行/双行、置顶、恢复默认位置、移除/添加。
- 设置协议新增 op：`set-monitor-capsule`、`monitor-capsule-topmost`、`monitor-metrics`。消息号：`WM_MONITOR_CAPSULE_REFRESH = WM_APP + 32`、`WM_ATRIUM_MONITOR_LIVE = WM_APP + 33`、`WM_ATRIUM_SET_CAPSULE = WM_APP + 34`（上游 `WM_TOAST_ACTIVATED = WM_APP + 31` 未动）。

**说明**

- 自由摆放与胶囊在 `widget_storage.cpp`、`desktop_widgets.*` 中共用工作区/障碍计算（胶囊作为障碍、面板可置顶），故合为一个 PR。未包含：任务栏布局（`pr/bar-layout`）、托盘常驻、通知/角标、`nowPlayingOpenOnHover`、Development 隔离；没有新增图标文件。
- 文档同步：`docs/DESIGN.md`/`DESIGN_EN.md` §18 自由摆放、监控胶囊、材质；`SETTINGS-PROTOCOL.md` 新键与 op；`CONTROLS.md` 图库检查器段；`locales/*.json` 三语新增 75 条。

## How it was verified

- Windows build: Windows 11 24H2，VS 2022 Build Tools 14.44，`./tools/build.ps1 -Tests -Ninja -NoPackage` 通过（309 targets）。
- Hardware (monitors, GPUs): 本机 3 台显示器（ROG Flow X13）；胶囊的 NVML/RAPL 读数在无对应硬件或权限时返回空值显示 `--`。
- What you tried on the desktop: 改动来自本机完整版本（同一套代码）多日使用；此 PR 分支只做了自动检查，未在此分支上重新人工试桌面。
  - `atrium_unit_tests`：497/497（含 `widget_layout`、`widget_stacking` 12 个新用例；`WidgetFreePlacementTest`、`WidgetPlacementTest`、`WidgetMultiDisplayTest`）。
  - `display_settings_tests --development`：42/42（含 11 个 `MonitorCapsule*`/`TopmostWidgetsCheckTheUnfocusedDisplayForFullscreen` 用例）。
  - `system_telemetry_tests`：`System telemetry offline checks passed.`
  - `desktop_widgets_lifecycle_tests --development`：3/3；`atrium_render_tests`：31/31（含 `MonitorCapsuleUsesOneInkAcrossMixedBackdrop`、`MonitorCapsuleAlignsTextAcrossRows`）。
  - `SettingsChecks`：202 keys 四方一致、1276 差分用例、17 滑块对齐，通过。
  - `./tools/check-localization.ps1`：通过（1400 源键，3 种语言）。
  - `./tools/lint.ps1`：clean（10 个警告均为既有 files-lines 提示）。
  - `dotnet build settings/Atrium.Settings -c Release -p:AtriumDevelopment=true`：0 错误 0 警告。

## Checklist

- [x] `./tools/build.ps1` passes（native 构建 + 以上检查）
- [x] No injection into Explorer/DWM, no system files touched, no security features disabled
- [x] No personal content in screenshots or results
- [ ] （可选）在运行中的桌面上试一遍并补截图
