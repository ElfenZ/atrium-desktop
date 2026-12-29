using System.Text;
using NotificationPoc.Model;
using NotificationPoc.Scenarios;
using NotificationPoc.Simulation;

namespace NotificationPoc;

/// <summary>
/// 纯离线验证工具：
///   dotnet run --project notification-poc            # 跑全部场景，并自检期望状态
///   dotnet run --project notification-poc -- --list  # 只列场景
///
/// 它没有在线模式：不发送通知、不注册 AUMID、不写注册表、不读用户通知，
/// 只操作进程内的合成来源与虚拟时钟。退出码 0 = 全部符合期望。
/// </summary>
public static class Program
{
    public static int Main(string[] args)
    {
        Console.OutputEncoding = Encoding.UTF8;

        if (args.Contains("--list", StringComparer.OrdinalIgnoreCase))
        {
            foreach (var scenario in ScenarioCatalog.All)
                Console.WriteLine($"{scenario.Id,-30} {scenario.Title}");
            return 0;
        }

        var problems = new List<string>();

        var duplicateIds = ScenarioCatalog.All.GroupBy(s => s.Id, StringComparer.Ordinal).Where(g => g.Count() > 1).Select(g => g.Key).ToList();
        foreach (var id in duplicateIds)
            problems.Add($"场景 id 重复：{id}");

        var unknownIds = ScenarioCatalog.All.Where(s => !ScenarioCatalog.ExpectedStatuses.ContainsKey(s.Id)).Select(s => s.Id).ToList();
        foreach (var id in unknownIds)
            problems.Add($"场景缺少期望状态：{id}");

        var orphanIds = ScenarioCatalog.ExpectedStatuses.Keys.Except(ScenarioCatalog.All.Select(s => s.Id), StringComparer.Ordinal).ToList();
        foreach (var id in orphanIds)
            problems.Add($"期望状态没有对应场景：{id}");

        var results = new List<ScenarioResult>();
        foreach (var scenario in ScenarioCatalog.All)
        {
            var result = scenario.Body(new ScenarioContext());
            results.Add(result);
            Print(result);
        }

        var failed = results.Where(r => r.Status == ScenarioStatus.Fail).ToList();
        var blocked = results.Where(r => r.Status == ScenarioStatus.Blocked).ToList();
        var mismatched = results.Where(r => ScenarioCatalog.ExpectedStatuses.TryGetValue(r.Id, out var expected) && expected != r.Status).ToList();

        // 自测工具自身的判别力：故意写错一条断言，必须被判为 FAIL；否则“全部通过”没有意义。
        var probe = new ScenarioBuilder("harness-probe", "自测探针", "断言写错时能否报错？")
            .Expect("故意写错", BannerOutcome.SuppressedBySourceToggle, BannerOutcome.Shown)
            .Build();
        if (probe.Status != ScenarioStatus.Fail)
            problems.Add("自测探针没有识别出错误断言：断言机制失效");
        Console.WriteLine($"自测探针：错误断言被判为 {probe.Label}（应为 FAIL）。");
        Console.WriteLine();

        foreach (var f in failed)
            problems.Add($"场景 FAIL：{f.Id}");
        foreach (var m in mismatched)
            problems.Add($"状态与预期不一致：{m.Id}（期望 {ScenarioCatalog.ExpectedStatuses[m.Id]}，实际 {m.Status}）");

        Console.WriteLine($"场景 {results.Count}：PASS {results.Count(r => r.Status == ScenarioStatus.Pass)}，BLOCKED {blocked.Count}，FAIL {failed.Count}");
        foreach (var b in blocked)
        {
            var unmet = string.Join("；", b.Conditions.Where(c => !c.Met).Select(c => $"{c.Label} 期望 {c.Expected}，实际 {c.Actual}"));
            Console.WriteLine($"  BLOCKED {b.Id}：{unmet}");
        }

        if (problems.Count == 0)
        {
            Console.WriteLine("自检：全部场景的状态与预期一致。");
            return 0;
        }

        foreach (var problem in problems)
            Console.WriteLine($"  {problem}");
        Console.WriteLine("自检：存在与预期不一致的场景。");
        return 1;
    }

    static void Print(ScenarioResult result)
    {
        Console.WriteLine($"[{result.Label}] {result.Id}  {result.Title}");
        Console.WriteLine($"  问题：{result.Question}");
        foreach (var c in result.Conditions)
            Console.WriteLine($"  {c}");
        foreach (var c in result.Checks)
            Console.WriteLine($"  {c}");
        foreach (var n in result.Notes)
            Console.WriteLine($"  注：{n}");
        Console.WriteLine();
    }
}
