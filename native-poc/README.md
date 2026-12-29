# Atrium native 核心离线合成验证（POC）

目标：在不改动业务仓库、不读真实通知、不写系统设置的前提下，用 Atrium 自己的生产代码（`atrium_core_lib.lib`）跑通三件事：

1. 合成快照：首轮基线、后续新增、重复、来源过滤；
2. 模拟 `BannerChromeOps`：隐藏横幅（勿扰 + AutoPlay）的写入顺序、恢复、失败与遗留记录撤销；
3. 额外模拟：面板打开时卡片被"按住"、面板关闭后只弹一次。

全部 29 个用例实测通过（`results.txt` 为一次完整运行输出）。

## 构建与运行

```
powershell -ExecutionPolicy Bypass -File build.ps1 -Run
```

`build.ps1` 找本机 VS2022 `vcvars64.bat`，用 `cl.exe` 以 Release / `/MT` / C++20 / `/W4` 编译 `src\*.cpp`，链接
`..\atrium-desktop\native\build\win-x64\core\atrium_core_lib.lib` 与 `indexer\atrium_index.lib`，导入库与
`Atrium.exe` 的链接行一致。产物 `build\poc.exe`。

### 数据目录守卫

生产 `DataDirectory()`（`settings_io.cpp`）会创建它解析到的目录，所以参数检查必须早于它。`main.cpp` 的做法：

- 不按子串判断。目标目录由 `poc.exe` 自身位置推出：`<poc.exe 所在目录>\..\data\runtime`，与 `--data-dir` 两者都经
  `GetFullPathNameW` 规范化（去尾部分隔符、转小写）后**精确相等**才继续；
- `--development` 缺失、`--data-dir` 缺失、指向别处（包括别处也叫 `native-poc` 的路径、`..` 上跳、上级目录本身）一律
  退出码 2，且在任何文件操作之前；
- 解析后再核对一次生产 `DataDirectory()` 的返回值与预期的相等，不等同样退出码 2；
- 测试数据的根目录是**每次运行新建**的 `poc-cases\run-<pid>-<tick>`，用 `create_directory`（单层，已存在即失败）
  创建，不是 `create_directories` 后复用；测试内的子目录同样只新建、不复用。代码里没有 `remove_all`，
  POC 不删除任何它没有创建的东西。

实测（每种都确认退出码与未落盘）：

```
poc.exe                                                        -> 2  缺 --development / --data-dir
--data-dir %LOCALAPPDATA%\Atrium                               -> 2  真实配置目录
--data-dir %TEMP%\native-poc\data\runtime                      -> 2  别处的同名路径，目录内容未被读写
--data-dir <native-poc>\data\runtime\..                        -> 2  规范化后不是那个目录
--data-dir <native-poc>\data                                   -> 2  上一级
--data-dir C:/PROGRAM FILE/System/Atrium-Dev/native-poc/data/runtime/   -> 0  大小写与尾斜杠归一后接受
```

运行后 `%LOCALAPPDATA%\Atrium` 下没有任何新文件（按时间戳核对过）。

## 哪些是生产代码，哪些不是

| 类别 | 内容 |
|---|---|
| 生产代码（直接链接自 `atrium_core_lib.lib`） | `ReadWpnToastSignature`、`ReadWpnShmStamp`、`IsWpnDatabaseFile`、`DiffGoneToasts` + `SeenToast`、`WpnChangeDeadline`、`NextWpnWaitMs`、`WpnFailureBackoffMs`、`ShouldLogWpnFailure`（`shell/notification_listener.cpp`）；`notification::HasExternalId`、`AddExternalId`、`WithdrawNotice`（`ui/notifications.cpp`）；`NoticeSourceEnabled`、`MessengerOfNotice`（`shell/messengers.h`）；`ApplyBannersHidden`、`PlanQuiet`、`SaveChromeRecord`、`ApplyUndoLeftover`、`kQuietProfile`（`shell/system_chrome.cpp`）；`notification::AcceptsNotificationPopup`（`ui/notification_layout.h`）；`DataDirectory`、`ReadTextFile`、`WriteTextFile`、`Log`（`settings_io.cpp`、`log.cpp`） |
| 复刻（生产函数在匿名命名空间里或依赖 WinRT/真实窗口，逻辑逐行照抄并标注 `REPLICA`） | `PollOnce` 的逐条规则（`src/listener_snapshot.cpp` 的 `Poll()`，每处注释写明对应的生产行）；`Notifications` 的 hold 定时器路径（`src/ui_block.cpp` 的 `PopupSim`，注释写明 `Layout` / `HandleTimerMessage(kHoldTimer)` 的生产行） |
| 替身（POC 自己实现，不触碰真实系统） | 合成 WPN 库（SQLite，WAL 模式，表结构照生产查询）`src/wpn_store.cpp`；`BannerChromeOps` 里的 `quietProfile` / `setQuietProfile` / `autoPlayBannerShown` / `setAutoPlayBanner` 用内存假壳，`saveRecord` 调**生产** `SaveChromeRecord` 写 `native-poc` 下的 `system.json` |

没有进入 POC 的生产部分：`winrt::UserNotificationListener`（`NotificationListener` 线程、`GetNotificationsAsync`、`AppInfo`）、`ToNotice` 里的 `StripInvisibleUiChars` / `SanitizeAutoPlayText`、`QuietProfile()` / `SetQuietProfile()` 的 `IQuietHoursSettings` COM、`SetAutoPlayBanner` 的 HKCU 写入、`Notifications` 的 Surface/D3D/消息循环。

链接证据：`poc.exe` 含生产 SQL 字符串 `SELECT Id, [Order], DataVersion, ArrivalTime, Payload FROM Notification WHERE Type LIKE ` 与生产日志串 `chrome: could not save recovery record; ...`；不含 `listener: mirroring Windows notifications (watching WPN store)`，说明 WinRT 监听线程整段没有被链入，POC 不可能读到真实通知。`data\runtime\logs\core.log` 是生产 `Log()` 写的 31 行，全部来自 `system_chrome.cpp`。

## 用例与结论

`wpn-store`（3）
- 合成库被生产读取函数接受：`ReadWpnToastSignature` 返回 2 条，`ReadWpnShmStamp` 接受合成的 `-shm` 头；
- 签名就是变更闸门：无变化时签名相等；新增、原地改文本、删除都会改变签名；WAL 提交改变 `-shm` 头；非 toast 行（`type='tile'`）不改变 toast 签名；
- 不可读/异构 schema/缺文件/截断 `-shm` 一律 `nullopt`，不会被当成"空签名"而误判没有变化。

`listener-snapshot`（7）
- 首轮基线：库里已有 3 条，首读 0 张卡、全部记为 seen 且未 posted；
- 后续新增 + 原地更新：两张卡（新 id 与更新 id 各一次）；
- 重复：签名闸门拦住第二次读；绕过闸门再读一次（模拟 fallback 轮询）也 0 张——逐条 hash 比对是第二层；
- 卡片身份（"重复不叠卡"）：同 source + `HasExternalId` 命中即视为同一张卡；同 id 不同来源不合并；两条 toast 合并到一张卡后，撤掉一条卡还在，撤掉最后一条才消失；
- 撤回：中心里删掉两条 → 两条撤回，按 id 升序；基线里从未发过卡的 toast 永不产生撤回；`notifyAlways` 下只撤回"前台发送方"那条，后台那条留在 seen 之外且不会补发；
- 被过滤的 toast：`FilteredToastStillWithdraws` 用同一个 `Poll` 造一条 QQ toast——监听线程照样记 `posted=true`，之后清掉它仍产生一次撤回（生产顺序见 `source-filter`）；
- 目录监听：真实 `ReadDirectoryChangesW` 监听合成库目录，生产 `IsWpnDatabaseFile` 命中 `wpndatabase.db-wal` 的变更；
- 退避与节拍：`NextWpnWaitMs`（无 watch 15 s / 空闲 5 min / 有活跃卡 1 min / pending 优先）、`WpnChangeDeadline`（200 ms 去抖，且不早于自回声窗口；已有更早 deadline 保留）、`WpnFailureBackoffMs`（1→2→4→…→60 s 封顶）、`ShouldLogWpnFailure`（前 3 次 + 每 100 次）。

`source-filter`（6）
- 发送方识别：WeChat/QQ/Feishu/WeCom/DingTalk 的 exe、显示名（含中文）、AUMID 都能命中；未知发送方为 None；messenger 自己的 source key 优先；
- master switch：`notifyListener` 关时，单开 `notifyWeChat` 也发不出卡；开后才发（`app_bars.cpp` 也只在 `notifyListener || notifyQQ` 时才创建监听器）；
- QQ 有独立开关；未知发送方只受 `notifyListener` 控制；
- 不串源：`notifyListener` + `notifyWeChat` 不会把 Feishu 通知带出来；`atrium` 源只看 `bar`；
- `FilterGatesTheCardNotTheSeenEntry`：按生产顺序分三步——监听线程先记录并投递到窗口（与设置无关），`HandleNoticeMessage` 再用 `NoticeSourceEnabled` 决定是否成卡，最后撤回走 `Post(unread=false) → Withdraw → WithdrawNotice`。2 条进、1 条成卡；被过滤那条的撤回命中 0 张卡，也不动另一张卡；
- `FilterDoesNotKeepTheToastOutOfTheSeenMap`：过滤**不**把 toast 挡在 seen 之外。`PollOnce` 在投递前就写了 `posted=true`，因此被过滤的 toast 之后仍会产生撤回（行为验证在 `listener-snapshot/FilteredToastStillWithdraws`），只是 UI 侧无卡可撤；本条验证生产 `WithdrawNotice` 对不存在的 id 不误伤其他卡。

本 POC 早先版本把这条写成"被过滤的 toast 不留 seen 条目"，顺序说反了。按 `notification_listener.cpp` 的 `PollOnce` 与 `app_handlers.cpp` 的 `HandleNoticeMessage`，实际是"先 seen、再投递、后过滤"。

`banner-chrome`（9）
- 隐藏：先写恢复记录，再写勿扰与 AutoPlay（顺序断言）；记录里 `quietRestore` 是用户原 profile；重复调用不再写；
- 恢复：把用户原 profile（如 PriorityOnly）放回，清空所有权，删掉 `system.json`；
- 用户中途自己改 profile：Atrium 放弃所有权，不再写第二次；
- 恢复失败：保留所有权与 `system.json`，重试成功后才清；
- 勿扰服务不可用：`quietReady=false`、`quietOurs=false`，记录里不写勿扰，只写 AutoPlay；
- 记录写不进去：整次隐藏不发生，勿扰与 AutoPlay 都不写，无半截记录；
- 遗留撤销：崩溃留下的 `system.json`（勿扰 + AutoPlay）被 `ApplyUndoLeftover` 还原并删除；用户已改过的 profile 不覆盖；
- 损坏记录：`{ not json` 被清掉，不重放；文件不存在时返回 false；
- `PlanQuiet`：priority-only 不算够（会放过 AutoPlay toast），无服务不动作。

`ui-block-simulation`（4，全部是模拟，不是生产行为证明）
- 面板打开时连来 3 张卡：0 次弹窗，`popupSuppressed=true`，hold 定时器已装；定时器到时面板仍开则什么都不做；
- 面板关闭后只弹 1 次，3 张卡按新到旧；
- 若面板先关、定时器后到，定时器自己的重检把卡弹出；
- 勿扰是 Atrium 造成时不压自己的卡（这条判断是生产 `AcceptsNotificationPopup`）；用户自己的勿扰、演示模式、前台全屏游戏会压；6 s 超时后弹窗消失、卡留在列表。

## 这组结果支持什么、不支持什么

支持：
- 生产读取层对真实形态的 WAL 库（含 `-wal`/`-shm`）可用，签名与 `-shm` 头都能感知提交，首轮读不会把已有通知当新卡弹出；
- 重复抑制有签名闸门和逐条 hash 两层，`DiffGoneToasts` 只撤回发过卡的条目，`notifyAlways` 的前台判定按发送方生效；
- 来源过滤是多级与关系（listener 总开关 + 分应用开关 + 特殊 QQ）。它是**成卡闸门**：被过滤的通知不会有卡、不计未读；
  但它在监听线程已记录 seen 之后才执行，所以被过滤的 toast 被清掉时仍会发出一次撤回，只是没有卡可撤，用户看不到影响。
- 横幅隐藏的写入顺序是"先落盘、后改系统"，恢复/失败/用户改动/崩溃遗留/损坏记录六条路径都由生产代码决定，且都会保持在"可撤销"或"已归还"状态。

不支持：
- 不证明真实 `UserNotificationListener` 链路（WinRT 轮询、`AppInfo` 读取、`CreationTime` 判定）的行为；
- 不证明 `QuietHoursSettings` COM 与 HKCU AutoPlay 写在真实系统上的效果，也不证明"关掉来源横幅后系统横幅确实不出现"；
- 不涉及 UI 线程、D3D 合成、消息循环，因此对"服务崩溃 → UI 挂起"的因果链没有任何证据；`ui-block-simulation` 只是把 hold 语义跑了一遍；
- 未运行 Atrium 仓库自带的 gtest 套件（需要 FetchContent 下载 googletest），POC 自带断言器。

一个顺带确认的生产语义：`DiffGoneToasts` 只撤回 `posted=true` 的条目，所以启动时已在通知中心的 toast 即使之后被清掉，也不会产生撤回——它本来就没有卡。

## 目录

```
build.ps1            构建 + 可选运行
results.txt          一次完整运行的输出（29/29）
src/harness.*        断言器（无 gtest 依赖）与每次运行新建的数据目录
src/wpn_store.*      合成 WPN 库（SQLite + WAL）
src/listener_snapshot.cpp  快照/重复/撤回/监听/节拍
src/source_filter.cpp      来源过滤（成卡闸门，含 seen 顺序说明）
src/banner_chrome.cpp      横幅与勿扰路径
src/ui_block.cpp           面板 hold 模拟（标注 SIMULATION）
data/runtime/        生产 DataDirectory() 落点：logs/core.log、poc-cases/run-*/（合成库与 system.json）
build/               poc.exe 与中间产物
```
