# Issue 草稿：托盘常驻图标（trayPins）与同一应用任务并入托盘图标

> 对应本地分支 `dev/local` 提交 `cd6e213` 中的托盘常驻改动。按上游 `CONTRIBUTING.md` 先开 issue 对齐设计。发布前删掉本段。
> 建议标题：**底栏常驻托盘图标：把指定应用的托盘图标固定在任务栏托盘入口旁，并合并同应用的运行任务**

## 建议 / Idea

- 新增 `trayPins` 设置（最多 16 个，与 `menuBarApps` 独立）：把指定应用的**唯一**托盘图标固定显示在底部任务栏托盘入口（`#tray`）旁边，实时图标、点击和右键行为与原生托盘一致。每一项可带 `trayGuid`（Explorer 注册的 GUID），有有效 GUID 时只认那一个注册，没有时按程序完整路径或 AUMID 唯一匹配；无法确认身份、有歧义或空间不足时不显示，现有图标仍可从托盘入口打开。
- 新增 `mergePinnedTrayTasks`（默认开）：当某个常驻托盘图标可见时，**同一应用**未固定到应用区的运行任务不再单独占一个任务栏按钮，而是并入该托盘图标（运行圆点、活动状态、提醒与角标都汇总到托盘项）；已固定到应用区的任务和无法确认身份的任务保持独立。即使被合并，应用仍在运行、仍可切换，只是入口换成托盘图标。
- 托盘固定图标直接读取聊天软件的角标；点击图标或应用回到前台时清零。

### 实现要点（供讨论）

- 新模块：`tray_pin_identity.h`（保存用 GUID 格式校验与身份解析）、`bar_tray_tasks.h`（把运行任务投影到真实存在的托盘槽，按身份匹配，带消失防抖）、`bar_right_ink.h`/`bar_right_layout.h` 中的槽位与命中区（与设计规范 §12 的可见间隙同源）。
- 点击语义：有 GUID 的项在宿主发送前校验快照的注册（pid、hwnd、uid），发送失败状态为 `TargetChanged` 时不按程序唤起其他图标；必要时回退到已存在的窗口（`WM_TRAY_PIN_ACTIVATE`），不再按程序名 fallback。仅未被发送的左键点击可以切到已有任务窗口；右键只对匹配到的托盘图标弹出其原生菜单，右键释放不能把托盘手势变成栏的上下文菜单（`menu_input.h`: `MenuMousePick`/`BarRightGesture`）。
- 隐私：开启通知隐藏正文等隐私模式时，抑制账号提示与可执行文件回退的 tooltip。
- 测试：`native/tests/tray_pin_identity.cpp` 22 个用例（GUID 规范化、重名不猜测、浏览器快捷方式不继承浏览器托盘身份、只在整槽可用时显示、空间只允许整槽等）。

## 现在的情况 / What happens now

- 托盘图标只在这个任务栏的托盘面板（点击托盘入口 `#tray` 的滑动面板）里出现；想要某个托盘图标常驻可见，目前只能依赖 Windows 自己的托盘设置，Atrium 的底栏不提供常驻。
- 同一应用既有固定任务又在运行托盘图标时，两处各占一个入口。

### 与上游近期改动的重叠（需要先对齐）

- 上游 `7abd4b6`「Prefer live messenger tray callbacks and follow native Explorer popup menus」和 `5605cbf`「Fix tray responsiveness…」刚重写托盘的回调选择与点击路径（`tray_actions.cpp`、`tray_model.h`、`tray_host.*`、`desktop_agent_host.cpp`）；本地方案改了同一批函数，合并模拟在该文件有 4 处冲突，并新增 `desktop_agent_ipc`/`desktop_agent_client` 的 `expected` 注册快照参数。
- 本地方案占用的 `WM_APP + 31` 与上游 `WM_TOAST_ACTIVATED` 相同，需要重新编号。

## 想要上游判断的点

- 是否接受“常驻托盘图标”这一功能方向（底栏托盘入口旁常驻 20 DIP 的托盘图标）？设计规范里底部栏右侧条目按字形墨迹等距排布，常驻托盘图标各占一槽、随托盘入口移动，是否需要单独的设计条目。
- `mergePinnedTrayTasks` 默认开启会改变现有用户任务栏的呈现（同一应用的任务按钮消失、并入托盘项）。上游是否接受默认开？还是默认关、由用户选择。
- 身份判定以 `trayGuid` 为主、路径/AUMID 唯一匹配为备，遇到歧义放弃，这一保守策略是否符合上游的托盘兼容原则。
- 若方向可行，可拆成：身份与槽位布局（纯函数 + 测试）→ 常驻图标的点击/右键路由 → 任务合并，分步提 PR。

## 参考图或视频 / Pictures or videos for reference

（发布前补充：常驻托盘图标与合并后任务项的截图，使用 `ATRIUM_PRIVACY=1` 和合成背景，不含他人的窗口与通知。）

## Windows 版本（可选）/ Windows version (optional)

版本 24H2（OS 内部版本 26100.2454）及以上验证。
