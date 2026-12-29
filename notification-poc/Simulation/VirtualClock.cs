namespace NotificationPoc.Simulation;

/// <summary>虚拟时钟（毫秒）。超时、退避、节流都按它推进，自测不需要真实等待。</summary>
public sealed class VirtualClock
{
    public long NowMs { get; private set; }

    public void Advance(long ms)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(ms);
        NowMs += ms;
    }
}
