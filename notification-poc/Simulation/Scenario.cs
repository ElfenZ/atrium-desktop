using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

public sealed record CheckResult(string Label, string Expected, string Actual, bool Passed)
{
    public override string ToString() => $"{(Passed ? "OK  " : "FAIL")} {Label}: 期望 {Expected}，实际 {Actual}";
}

/// <summary>一条“测试条件”。任一条不成立时整个场景判 BLOCKED，不把环境问题算成来源开关的结论。</summary>
public sealed record ConditionResult(string Label, string Expected, string Actual, bool Met)
{
    public override string ToString() => $"{(Met ? "成立" : "不成立")} {Label}: 期望 {Expected}，实际 {Actual}";
}

public sealed record ScenarioResult(
    string Id,
    string Title,
    string Question,
    ScenarioStatus Status,
    IReadOnlyList<ConditionResult> Conditions,
    IReadOnlyList<CheckResult> Checks,
    IReadOnlyList<string> Notes)
{
    public string Label => Status switch
    {
        ScenarioStatus.Pass => "PASS",
        ScenarioStatus.Blocked => "BLOCKED",
        _ => "FAIL",
    };
}

/// <summary>场景构造器：先登记条件，再登记断言。</summary>
public sealed class ScenarioBuilder(string id, string title, string question)
{
    readonly List<ConditionResult> _conditions = [];
    readonly List<CheckResult> _checks = [];
    readonly List<string> _notes = [];

    public ScenarioBuilder Condition(string label, object expected, object actual, bool met)
    {
        _conditions.Add(new ConditionResult(label, Text(expected), Text(actual), met));
        return this;
    }

    public ScenarioBuilder Expect(string label, object expected, object actual)
    {
        _checks.Add(new CheckResult(label, Text(expected), Text(actual), Equals(expected, actual)));
        return this;
    }

    public ScenarioBuilder Note(string text)
    {
        _notes.Add(text);
        return this;
    }

    public ScenarioResult Build()
    {
        var conditionsMet = _conditions.All(c => c.Met);
        var checksPassed = _checks.All(c => c.Passed);
        var status = !conditionsMet ? ScenarioStatus.Blocked : checksPassed ? ScenarioStatus.Pass : ScenarioStatus.Fail;
        return new ScenarioResult(id, title, question, status, _conditions, _checks, _notes);
    }

    static string Text(object value) => value switch
    {
        BannerOutcome outcome => Display.Of(outcome),
        null => "null",
        _ => value.ToString() ?? "",
    };
}

public static class Display
{
    public static string Of(BannerOutcome outcome) => outcome switch
    {
        BannerOutcome.Shown => "显示横幅",
        BannerOutcome.SuppressedBySourceToggle => "无横幅（仅该来源开关关闭）",
        BannerOutcome.SuppressedBySuppressPopup => "无横幅（单条 SuppressPopup）",
        BannerOutcome.SuppressedByGlobalQuiet => "无横幅（全局勿扰）",
        _ => outcome.ToString(),
    };
}

/// <summary>一个命名场景：标题、要回答的问题、场景主体。</summary>
public sealed record Scenario(string Id, string Title, string Question, Func<ScenarioContext, ScenarioResult> Body);
