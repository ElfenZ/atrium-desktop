# Atrium 上游跟进清单

## 2026-12-27 · 3.4.0 审查修复

`sync/upstream-340` 最新候选为 `eff36084f83749f956d7534d7760bc624c00126d`。功能修复提交 `f8b1eea9fbe37f8aa32e4bce5dddbd6616a778d8`。

**系统勿扰会让本机崩溃，通知必须保留本地行为。** 本次撤销初次候选允许旧通知设置恢复的例外：启动、守护、后台和退出均不访问 Windows 勿扰服务或 AutoPlay 横幅。`system.json` 的旧通知字段忽略，只保留任务栏隐藏与自动隐藏恢复。Spotlight 中用户主动打开 Windows 通知设置的入口不变。

任务栏角标改用上游有边界的 AUMID 匹配。QQ 音乐和微信开发者工具保留各自的通用角标，QQ/TIM 和微信收到各自未读数。Development 和正式版均已重新构建；相关原生测试 10 项、显示与通知状态测试 4 项、通知稳定性 86 项及 `SettingsChecks` 的 1517 项差分通过。正式 ZIP 已静态校验，没有启动产品或安装器。

正式版与 `Atrium-3.4.0-Setup-win-x64.exe` 位于 `C:\Program File\System\Atrium-Dev\atrium-sync-340\dist`。NSIS 安装器拒绝覆盖非空目录，不退出或卸载旧版，也不迁移旧数据。单独执行旧版卸载或内置更新时，旧进程仍可能在退出时执行其原有勿扰恢复。[构建、安装脚本和测试日志](../integration-checks/replay-upstream-340-review-fixes/)。

## 2026-12-27 · 上游 3.4.0 同步候选

独立工作树为 `C:\Program File\System\Atrium-Dev\atrium-sync-340`，分支 `sync/upstream-340`，基于 `faf3d9ed193ee2be855d8cd949109300a7730557`，包含上游新增的 35 笔提交。三笔本地提交按下表重放，原中文说明不变：

| 原提交 | 候选提交 |
| --- | --- |
| `0f6fb9049bd8622b5fd8a1b095ecb324cfeddd07` | `5b0f33b4cadea53d2d3aa0073312736bddad87c9` |
| `c05cb5443142e220b7db03f3b2d8207fe12752ee` | `5ead37934639e71061e924e38e31d7a2f78e4b35` |
| `01d48c8951aa85117838156670afc6c16c24bda9` | `f892e3942e1dd7f2535f2dfe2b288556c018d36b` |

补充修复分别记为 `c02743f4cb44f806d8fe267b98f834c862ea9132`（设置入口、托盘预览及检查）和 `fe4668ff9f2224b93005aa272e0413ae855e10e5`（第二托盘角标边界及回归用例）。

**系统勿扰会让本机崩溃，通知必须保留本地行为。** Windows 通知和飞书静默入中心，微信原卡片路径保留。`hideBanners=true` 仍可读写，但运行时无效，设置中心无入口。控制中心勿扰只暂停 Atrium 卡片；不切换 Windows 勿扰、专注助手或 AutoPlay 横幅。只有旧 `system.json` 的恢复记录仍可用于撤销旧版改动。

菜单栏系统监控采用 3.4.0 面板，读本地 `system_telemetry`；监控胶囊保持原样。保留底栏右侧排序、独立间距、默认仅网络图标的 `wifi` 样式、16 DIP 图标间距、自由小组件、第二托盘及托盘旁横幅。`imeBubbleWithBar` 默认关闭；`WM_WIN_KEY_FALLBACK` 留在 `WM_APP+34`，胶囊设置移到 `WM_APP+36`。

`tools/build.ps1 -Development -Tests -Ninja` 完成原生核心和 WinUI 发布；原生单元 194 项、显示设置 29 项、IME 动画 38 项、通知稳定性 91 项、离线遥测全部通过。`SettingsChecks` 的 241 个设置键、1517 个 C++/C# 差分用例和 19 个滑块对照通过；本地化及 lint/clang-format 通过，lint 仅有 17 条文件行数提示。[构建、测试和 range-diff 日志](../integration-checks/replay-upstream-340/)。

开发版产物在 `C:\Program File\System\Atrium-Dev\atrium-sync-340\dist\Development\Atrium`。默认数据目录为 `%LOCALAPPDATA%\AtriumDevelopment`，Core 和 Lifecycle 管道均带 `.Development`；它与正式版的数据和 IPC 隔离，但仍共用 Windows 桌面和 Shell。本次没有启动产品。待实机核对三处托盘的拖放/双击、托盘旁横幅和通知点击、菜单栏监控读数、多屏切换后的胶囊和照片小组件。

## 上次同步

2026-12-24 · [wynter-yaxley/atrium-desktop](https://github.com/wynter-yaxley/atrium-desktop) · 本地 `main` 已从 `d5a7434` 快进 136 个提交，与 `upstream/main` 同为 `7b9ef0e`。`dev/local` 已在 `7b9ef0e` 上重放为 `0f6fb90`，原提交保存在 `backup/dev-local-cd6e213`。

自用版以简洁的底部任务栏为主，常用入口和托盘操作无需开启顶部菜单栏。旧 PR 和 Issue 均已关闭。

## 底部任务栏：全部保留本地

A · [#518 已关闭，未合并](https://github.com/wynter-yaxley/atrium-desktop/pull/518#issuecomment-7837072803)。不再向上游提交 PR。后续同步时保留以下行为：

- A1 `dockRightOrder`：底部任务栏右侧条目可排序。
- A2 `statusSpacing`：右侧条目按可见间隙等距排列。
- A4 `groupSpacing`：允许调整分隔线两侧留白，默认保持当前视觉效果。

- A3 默认使用只显示网络图标的 `wifi` 样式。

本地 `iconSpacing` 默认值为 16，应用图标默认按外框裁切放大，开始、启动台、聚焦搜索和应用合组居中。上游 `native/core/settings.h:82` 和 `settings/Atrium.Settings/BarSettings.cs:41` 的间距默认值均为 4，`docs/SETTINGS-PROTOCOL.md:66` 写的是 5，核对默认外观时注意这处差异。

## 其他功能保留本地，不再拆 PR

- **F · [#516 已主动关闭](https://github.com/wynter-yaxley/atrium-desktop/issues/516)**。本地保留系统通知静默入通知中心、通用应用角标、停止接管勿扰。上游已有聊天软件角标；[#464](https://github.com/wynter-yaxley/atrium-desktop/issues/464) 已通过 `5605cbf` 调整勿扰策略并关闭，仍保留接管。若继续移植，先核对 `795fb9d` 的通知激活消息、`WM_APP + 31` 编号和 `0e94a96` 的系统通知跳转。
- **D · 播放卡片悬停展开**。移植 `nowPlayingOpenOnHover` 时核对新版歌词、侧栏与播放卡片的悬停行为。
- **G · Development 身份隔离**。仅用于本地开发。

- **B+C · [#519 已关闭，未合并](https://github.com/wynter-yaxley/atrium-desktop/pull/519#issuecomment-7837074463)**。维护者保留小组件网格布局，不接受监控胶囊或直接访问厂商驱动。本地保留自由摆放和遥测，移植时先比对 `8036e95` 的分屏配置、`24edfbe` 的布局恢复和 `b0230b8` 的网络读数共享。
- **E · [#517 已关闭，不计划实现](https://github.com/wynter-yaxley/atrium-desktop/issues/517#issuecomment-8016039211)**。底部常驻托盘图标和运行任务合并不再拆 PR。本地保留底部入口，上游顶部菜单栏固定功能（#537）不能替代这一需求。

## 本地分支与原稿

自用版重放时已解决 65 个文件的冲突。`0f6fb90` 之后的四项修复仍在工作树，单独取该提交会漏掉通知激活隔离、副屏底栏托盘、拆分窗口匹配、旧版小组件布局来源修复。原生核心和 WinUI 设置构建通过。修复后通过 143 条原生单元测试、24 条显示设置测试、48 项通知稳定性检查和遥测离线检查。重放阶段另通过 3 条桌面代理测试和 1,423 个设置差分用例。日志见 `../integration-checks/replay-cd6e213/`。实机待验：底部托盘与通知点击、多屏热插拔、小组件位置恢复和硬件读数。

旧 PR 分支仅供查阅：`pr/bar-layout`（`f2e10a8`）、`pr/widgets`（`8ac3b5d`）。

已发正文：[任务栏](final-pr-bar.md) · [小组件与监控](final-pr-widgets.md) · [托盘](final-02.md) · [通知](final-01.md)。原始草稿：[A](pr-bar-layout-body.md) · [B+C](pr-widgets-body.md) · [E](02-pinned-tray-icons.md) · [F](01-notification-center-and-badges.md)。
