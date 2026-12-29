# notification-poc

离线验证工具：在**不接触真实通知**的前提下，核对“按应用留通知中心、只关该来源横幅”这条路是否成立，以及退出时能否恢复。

全部逻辑在进程内运行。工具不发送通知、不注册 AUMID、不写注册表、不读用户通知、不联网，也没有在线模式。

## 运行

```powershell
dotnet run --project "C:\Program File\System\Atrium-Dev\notification-poc"
dotnet run --project "C:\Program File\System\Atrium-Dev\notification-poc" -- --list
```

退出码 `0` 表示所有场景的状态与预期一致（`BLOCKED` 也算符合预期，它说明条件不成立）；`1` 表示有场景 FAIL 或与预期不符。

## 验证的问题

1. 普通 Toast 是否显示横幅，并留在通知中心（对照组）。
2. 只关**该来源**的横幅后，消息是否仍进中心、仍能被监听读成卡片（实验组）。
3. 单条 `SuppressPopup` 能不能代替来源开关（不能，反面案例）。
4. 退出时是否把被接管的来源恢复成原值；原本已关闭的不被误开。
5. 关横幅期间用户自己改设置，退出是否覆盖用户（不覆盖）。
6. 监听失权、读失败退避时，计数、卡片与横幅各自怎样变化。
7. 全局勿扰开着时，对照是否还能成立（不能，判 BLOCKED）。
8. 是否碰得到 PoC 命名空间以外的来源（碰不到）。
9. 上次异常退出留下的记录，启动是否先恢复；服务不可用时是否保留记录。
10. 按来源计数是否只统计该来源。
11. 退出顺序：先恢复横幅、再等监听线程；停止入口能否分辨两种顺序。

## 模型与真实系统的对应

| 工具里的对象 | 对应的真实对象 | 说明 |
| --- | --- | --- |
| `SyntheticSource` | 一个 AUMID | 只允许 `Atrium.NotificationPoc.*` 命名空间，其它一律抛错 |
| `SourceSettings.BannersEnabled` | 设置 → 通知 → 某来源 → “显示通知横幅” | 只作用于这一个来源 |
| `SettingsStore.GlobalDoNotDisturb` | 设置 → 系统 → 通知 → 请勿打扰 | 工具没有任何打开或关闭它的路径 |
| `WpnStore.Center` | 通知中心 / `wpndatabase.db` | 横幅与留存分开判定 |
| `ListenerSim` | `native/core/shell/notification_listener.cpp` | 首轮不补卡、失权 30 秒复查、读失败 1s→60s 退避 |
| `BannerGuard` + `BannerHold` | `system.json` 的 `quiet` / `quietRestore` | 这里记录的是来源横幅原值 |
| `AppSession.Exit` | `SystemChrome::RestoreForExit` | 先恢复横幅，再等监听线程退出 |
| `ListenerSim.StopWaiting` | 退出时 join 监听线程 | 按虚拟时钟真等，卡住等满上限后如实报告没等到 |

离线镜像只保证行为顺序和判定条件一致，不验证 WinRT 调用、WPN 数据库格式或 UI 呈现。

## 退出顺序与它的可证伪断言

真实实现在退出时 join 监听线程。如果恢复排在 join 之后，监听卡住就等于横幅永远回不来。`AppSession.Exit` 因此先恢复、再等 join：

```csharp
RestoredOnExit = Guard.RestoreBanners();
StopResult = Listener.StopWaiting(() => BannerMatchesHold(held), JoinTimeoutMs);
```

`StopWaiting` 不是立即返回：正常时按虚拟时钟等 `ExitLatencyMs`，`HangOnJoin` 时等满 `JoinTimeoutMs` 并返回 `Joined = false`。它在“开始等”的一刻调用探针采样，得到 `RestoreObservedAtStopEntry`。

场景 L 用两条只差先后的路径对拉这个采样：

| 路径 | 入口采样 | 等待时长 | `Joined` |
| --- | --- | --- | --- |
| 正常顺序（先恢复，再等） | `true` | 5 000 ms（卡住）/ 150 ms（正常） | 卡住时 `false`、正常时 `true` |
| 逆序负例 `ExitReversedForProbe`（先等，再恢复） | `false` | 5 000 ms | `false` |

`ExitReversedForProbe` 只用于证明判据不是空转，不是可用路径：它等满超时后仍会继续恢复；真实实现若是不带超时的 join，监听卡住就永远走不到恢复。

变异测试（实跑）：把 `Exit` 临时改回“先等 join 再恢复”，L 立刻在「停止入口采样：横幅已恢复」上报 FAIL、退出码 1；改回后恢复全绿。这一步证明断言能识别错误顺序。

## 与 Atrium 现有实现的关键差异

`hideBanners` 走的是系统勿扰：`SetQuietProfile(Microsoft.QuietHoursProfile.AlarmsOnly)`（`native/core/shell/system_chrome.cpp`、`native/core/shell/system_chrome.h`），会压掉**所有**应用的横幅，还额外关掉 AutoPlay 的横幅。本工具的 `BannerGuard` 只改一个来源的横幅开关。

`notification_listener.h` 的注释已经写明这个边界：系统横幅是否出现，取决于用户在 Windows 里是否关掉该应用的横幅。Atrium 没有改这个开关的路径。

## 手动步骤（不属于本工具，也不在本次范围内）

工具本身没有真机路径。下面只是以后若要做真机核验时需要人工完成的动作，届时另行授权：

1. 在 Windows 设置 → 系统 → 通知里，把全局“请勿打扰”保持关闭。
2. 用一个专用测试来源（独立 AUMID，不指向任何真实 IM）发一条普通通知，确认出现横幅并进入通知中心。
3. 设置 → 通知 → 该来源 → 关闭“显示通知横幅”，再发一条：应无横幅，中心里仍有一条。
4. 读中心并按该 AUMID 过滤计数，确认计数随发送增加；不要用全量历史。
5. 恢复该来源的横幅开关，确认退出后横幅回来；核对设置里其它来源和全局勿扰没有被改动。

## 测试条件与结果怎么读

每个场景分两层输出：

- `成立 / 不成立`：测试条件。任一条不成立，场景判 `BLOCKED`，其中的断言不作为结论。
- `OK / FAIL`：结果断言。

全局勿扰开着是唯一会触发 `BLOCKED` 的条件：对照组也没有横幅时，无法把“无横幅”归因于来源开关。

## 目录

```
Model/        合成来源、来源设置、枚举
Simulation/   虚拟时钟、设置存储、通知中心、监听镜像、横幅接管、会话退出
Scenarios/    12 个场景与期望状态
Program.cs    入口与自检
```
