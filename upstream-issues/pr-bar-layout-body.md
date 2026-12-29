# PR 草稿：pr/bar-layout → Wynter-Yaxley:main

分支：`ElfenZ/atrium-desktop:pr/bar-layout`（commit `f2e10a8`，基于 `upstream/main` `ba369ae`）
建议标题：`底部栏右侧条目按可见间隙排布并支持排序 / Dock right-hand slots by visible gap and ordering`

## What

底部栏的右侧条目（托盘、通知、输入法、状态、正在播放、时钟、文件夹堆叠、显示桌面）改为按**可见间隙**等距排布，并可由用户调整顺序。

- `statusSpacing`（0–40 DIP，默认 12）：底部栏右侧每个槽宽 = 字形墨迹宽 + `statusSpacing`，字形居中、两侧各留一半，奇数间隔允许半像素；槽相接，不随空间不足压缩。`bar_right_ink.h` 里从各绘制函数推导字形墨迹宽（`dockink::*`），核心与设置预览（`DockInk.cs`、`bar_right_ink.h`）共用同一推导。时钟按最长一行排版宽度预留，省去额外的 22 DIP。其他边缘保留旧排布。
- `dockRightOrder`：任务栏右侧各项从左到右的顺序；未知项和重复项去掉，缺失项按默认顺序补在末尾，关闭的项保留位置。设置页「任务栏」新增“任务栏右侧顺序”列表（拖动与上移/下移）。
- `iconSpacing` 默认由 4 改为 16 DIP（已保存的值不被覆盖），含义收窄为**相邻应用底板之间的间距**；新增 `groupSpacing`（0–40 DIP，默认 14）控制底部栏分隔线两侧的留白，宽度不足时先等量收紧这两侧，再收紧应用间距、收窄底板，最后溢出。
- Dock 组：开始、启动台、聚焦搜索与任务栏应用（含溢出）合为一组、同一步距，整组在栏内容左端与分隔线之间居中，固定宽度时同样。
- `statusStyle` 新增默认值 `wifi`（只显示网络图标），保留 `ring` 与 `icons`。
- 任务栏应用图标按不透明外框裁切放大（上限 1.25×，全幅方形图标不动），结果按版本和像素缓存复用同一纹理 id；只作用于任务栏。
- 设置页预览（`BarFace.cs`、`MainWindow.Hero.cs`）按同一规则计算；`docs/DESIGN.md`、`DESIGN_EN.md` §13 与 `docs/SETTINGS-PROTOCOL.md` 已同步。

不包含：托盘常驻、通知/角标、监控胶囊、小组件改动（在另外的分支）。

## How it was verified

- Windows build: Windows 11 24H2，VS 2022 Build Tools 14.44，`./tools/build.ps1 -Tests -Ninja -NoPackage` 通过。
- Hardware (monitors, GPUs): 本机（3 台显示器，ROG Flow X13）。
- What you tried on the desktop: 在本地完整版本（同一套改动）中运行过数天；此 PR 分支只做了如下自动检查，未在此分支上重新人工试桌面。
  - `atrium_unit_tests`：487/487 通过（含新增 `native/tests/bar_dock_layout.cpp` 4 个用例：默认顺序与槽宽、应用间隙与状态间隙独立、分隔线两侧留白拟合、图标外框裁切与缓存）。
  - `display_settings_tests`：31/31 通过（含 `GroupSpacingRoundTripsAndClamps`、`DockRightOrderKeepsKnownSlotsAndAppendsMissing`）。
  - `atrium_render_tests`：`BarPainterRenderTest.StatusGlyphsStayInTheirSlotsAtFourDpis` 通过（1.0/1.25/1.5/2.0 四档 DPI）。
  - `SettingsChecks`：169 keys 四方一致、1025 差分用例、19 滑块对齐，通过。
  - `./tools/check-localization.ps1`：通过（1327 源键，3 种翻译）。
  - `./tools/lint.ps1`：clean（8 个警告均为既有文件的 file-lines 提示）。
  - `dotnet build settings/Atrium.Settings`：0 错误 0 警告。

## Checklist

- [x] `./tools/build.ps1` passes（native 构建 + 以上检查）
- [x] No injection into Explorer/DWM, no system files touched, no security features disabled
- [x] No personal content in screenshots or results
- [ ] （可选）在运行中的桌面上试一遍并补截图
