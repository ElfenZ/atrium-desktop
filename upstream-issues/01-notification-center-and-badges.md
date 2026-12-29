# Issue 草稿：通知静默入通知中心、按应用计数角标、不再接管系统勿扰

> 对应本地分支 `dev/local` 提交 `cd6e213` 中的通知相关改动。按上游 `CONTRIBUTING.md`「大于拼写修正的改动先开 issue」提，先对齐行为再谈 PR。
> 发布前删掉本段。建议标题：**通知：Windows 通知改为静默记入通知中心并按应用计数角标，停止接管系统勿扰设置**

## 建议 / Idea

三件相互关联的行为调整：

1. **系统通知静默入中心**：`notifyListener`（以及 QQ、飞书、Kiki 的独立开关）读取到的 Windows 通知不再弹出 Atrium 卡片，而是静默记入 Atrium 通知中心（`shell/notification_inbox.h` 承载会话与生命周期），横幅仍由 Windows 按用户设置显示。飞书消息同样静默记入、保留角标；QQ 只取它的 Windows 通知，不再从托盘闪烁生成占位卡片。新增 `notifyKiki`（按应用 ID `com.kiki.desktop` 或进程 `kiki-desktop.exe` 识别）。
2. **任务栏角标按应用计数**：除白名单应用和聊天软件沿用各自计数外，任何到达 Atrium 的未读通知都按 AUMID / 可执行文件 / 应用名 / 进程匹配到任务栏项或常驻托盘项计数；应用回到前台、通知被点开/关闭/清除时归零，应用退出且任务项消失时清除它的通用角标。其他应用的任务项或托盘闪烁每轮只在开始时加 1，同一进程 1.5 秒内只计一次，与通知计数取较大值；超过 99 显示 `99+`。
3. **停止接管勿扰**：`hideBanners` 改为仅保留读写的兼容字段，不再改写 Windows 的请勿打扰（`Microsoft.QuietHoursProfile.*`）和 AutoPlay 横幅开关；`system.json` 仅用于恢复旧版本留下的系统改动。这样也避免和用户在 Windows 里自己切换专注模式互相覆盖。

## 现在的情况 / What happens now

- `notifyListener` 现在把其他应用的 Windows 通知显示成 Atrium 弹出卡片，系统横幅仍会出现（除非用户在 Windows 里关掉该应用横幅）。QQ 托盘闪烁没有通知时，会生成“QQ · 新消息”占位卡片；企业微信、钉钉同样由窗口/托盘闪烁生成卡片。
- `hideBanners` 打开时会把系统勿扰设为“仅闹钟”并重试自动播放（AutoPlay）的横幅开关；关闭或退出时恢复。
- 任务栏角标只来自聊天软件和应用自身注入的未读数，系统通知本身不计数。

### 与上游近期改动的重叠（需要先对齐）

- 上游 `795fb9d`（#417）刚给 listener 加上 toast 动作跟踪（`WM_TOAST_ACTIVATED`、`toastCreated`）；本地方案把 listener 重构成 `NotificationListenerState`（宿主唤醒不带负载、`TakeNotices()` 排空当前会话），两套结构正面冲突（合并模拟在该文件有 5 处冲突）。
- 上游 `5605cbf` 刚加入 `quietPriority` 兼容不同 Windows 版本的勿扰配置目标；本地方案是**移除**勿扰接管，方向相反。
- `WM_APP + 31` 在上游用于 `WM_TOAST_ACTIVATED`，本地方案另有用途，合并时需重新编号。

## 想要上游判断的点

- 是否接受把“Windows 通知显示为 Atrium 卡片”改成“静默记入通知中心 + 角标”为主行为？还是保留弹出卡片作为选项（例如 `notifyPopup` 之类的开关）？
- 移除勿扰接管、只保留恢复旧记录，是否符合上游对 `hideBanners` 的方向？上游更希望继续接管并修跨版本目标，还是放手给 Windows？
- `notifyKiki` 这类具体产品名的专用识别，上游是否愿意接受，还是更愿意做成通用的应用白名单/自定义规则？
- 如果方向可行，我按上游 preferences 拆成小 PR：先角标，再通知中心收纳，最后勿扰字段处置。

## 参考图或视频 / Pictures or videos for reference

（发布前补充：通知中心界面与任务栏 99+ 角标的截图，使用 `ATRIUM_PRIVACY=1` 和合成背景。）

## Windows 版本（可选）/ Windows version (optional)

版本 24H2（OS 内部版本 26100.2454）及以上验证。
