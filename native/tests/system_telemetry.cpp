// No PDH or Atrium process: covers the policies used by the sampler and menu bar.
#include "shell/network_monitor.h"
#include "shell/system_telemetry.h"
#include "shell/system_telemetry_readings.h"
#include "ui/system_telemetry_text.h"

#include <iostream>
#include <limits>
#include <string_view>

using namespace atrium;
using namespace atrium::telemetry;

// The offline target tests label selection without loading localization resources.
namespace atrium {
const wchar_t* Tr(const wchar_t* key, const wchar_t*) { return key; }
} // namespace atrium

namespace {

struct FakeNvml {
    using Device = unsigned;
    struct Gpu {
        bool displayActive = false;
        std::optional<unsigned> temperature, power, fan;
        std::optional<double> load = std::nullopt;
    };

    bool loaded = true, initialized = true, lost = false;
    unsigned count = 0;
    std::array<Gpu, 2> gpus{};
    int loads = 0, inits = 0, closes = 0, counts = 0, handles = 0, temperatures = 0, powers = 0, fans = 0;

    bool Load()
    {
        ++loads;
        return loaded;
    }
    bool Init()
    {
        ++inits;
        return initialized;
    }
    void Close()
    {
        ++closes;
        lost = false;
    }
    std::optional<unsigned> Count()
    {
        ++counts;
        return count;
    }
    std::optional<Device> DeviceAt(unsigned index)
    {
        ++handles;
        return index;
    }
    bool DisplayActive(Device device) const { return gpus[device].displayActive; }
    std::optional<unsigned> Temperature(Device device)
    {
        ++temperatures;
        return gpus[device].temperature;
    }
    std::optional<unsigned> PowerMilliwatts(Device device)
    {
        ++powers;
        return gpus[device].power;
    }
    std::optional<unsigned> FanPercent(Device device)
    {
        ++fans;
        return gpus[device].fan;
    }
    std::optional<int> Utilization(Device device) const { return LoadPercent(gpus[device].load); }
    bool DeviceLost() const { return lost; }
};

struct FakeDsts {
    bool available = true, failMiddle = true;
    int opens = 0, closes = 0, reads = 0;

    bool Open()
    {
        ++opens;
        return available;
    }
    void Close() { ++closes; }
    std::optional<int32_t> Query(uint32_t id)
    {
        ++reads;
        switch (id) {
        case 0x00120094: return 65536 + 64;
        case 0x00120097: return 65536 + 54;
        case 0x00110013: return 65536 + 59;
        case 0x00110014: return 65536 + 32;
        case 0x00110031: return failMiddle ? std::nullopt : std::optional<int32_t>{65536};
        default: return std::nullopt;
        }
    }
};

} // namespace

int main()
{
    int failures = 0;
    const auto check = [&](bool ok, const char* message) {
        if (!ok) {
            std::cerr << message << '\n';
            ++failures;
        }
    };
    check(!CapsuleNetworkRate(true, false, 1, 100, 300) && !CapsuleNetworkRate(true, true, 0, 100, 300) && !CapsuleNetworkRate(true, true, 1, 300, 100),
          "a switch, first sample or reset has no rate");
    check(CapsuleNetworkRate(false, false, 0, 0, 0) == 0.0 && CapsuleNetworkRate(true, true, 2, 100, 300) == 100.0,
          "disconnection is zero; continuous samples use elapsed time");
    check(NetworkRateText(std::nullopt, L"mb") == L"--" && NetworkRateText(0, L"mb") == L"0 B/s" && NetworkRateText(1536, L"auto") == L"1.5 KB/s" &&
              NetworkRateText(1572864, L"mb") == L"1.5 MB/s" && NetworkRateText(1572864, L"kb") == L"1536.0 KB/s",
          "the display unit never changes the rate or disconnected state");
    check(PreferCurrentCapsuleAdapter(100, 150) && !PreferCurrentCapsuleAdapter(100, 151) && !PreferCurrentCapsuleAdapter(0, 100),
          "similar rates retain the current adapter; strong competitors may take over");
    const SystemTelemetrySnapshot empty;
    check(!empty.diskReadBytesPerSecond && !empty.diskWriteBytesPerSecond && !empty.gpuDedicatedBytes && !empty.gpuSharedBytes && !empty.packageWatts,
          "missing PDH readings default to absent");
    check(!empty.cpuTemperatureCelsius && !empty.gpuTemperatureCelsius && !empty.cpuFanRpm && !empty.gpuFanRpm && !empty.middleFanRpm && !empty.gpuWatts,
          "missing temperatures, fans and GPU power default to absent");
    check(!CounterValue(false, 42.0) && !CounterValue(true, -1.0) && !CounterValue(true, std::numeric_limits<double>::quiet_NaN()) &&
              !CounterValue(true, std::numeric_limits<double>::infinity()),
          "invalid status, negative and nonfinite readings are absent");
    check(CounterValue(true, 0.0) == 0.0 && PercentText(0) == L"0%" && MemoryText(0.0) == L"0 KiB" && WattsText(0.0) == L"0.0 W",
          "a valid zero remains a reading");
    check(PercentText(empty.gpuPercent) == L"--" && MemoryText(empty.gpuSharedBytes) == L"--" && WattsText(PackageWatts(std::nullopt)) == L"--",
          "missing readings display two dashes");
    check(WattsText(PackageWatts(CounterValue(true, 15396.420202))) == L"15.4 W" && MemoryText(512.0 * 1024 * 1024) == L"512.0 MiB",
          "RAPL milliwatts and adapter bytes format in their displayed units");

    CounterRecovery rate, gauge;
    const auto t = CounterRecovery::Clock::time_point{};
    check(rate.CanOpen(t) && rate.Warmup(true) && !rate.Warmup(true) && !gauge.Warmup(false), "rate needs two samples; gauge does not");
    check(!rate.ReadFailed(false) && !rate.ReadFailed(false) && !rate.ReadFailed(true), "a valid sample clears consecutive failures");
    check(!rate.ReadFailed(false) && !rate.ReadFailed(false) && rate.ReadFailed(false), "sustained invalid reads request a rebuild");
    rate.Reset(t);
    check(!rate.CanOpen(t + std::chrono::seconds(9)) && rate.CanOpen(t + std::chrono::seconds(10)) && gauge.CanOpen(t) && rate.Warmup(true) &&
              !rate.Warmup(true),
          "only the failing counter backs off and the rebuilt rate waits for a fresh baseline");

    check(!DstsTemperature(65536) && DstsTemperature(65537) == 1 && DstsTemperature(65660) == 124 && !DstsTemperature(65661),
          "DSTS temperature uses the signed word offset and rejects out-of-range values");
    check(DstsFanRpm(0x00030078) == 12000 && !DstsFanRpm(0x00010079) && !DstsFanRpm(std::nullopt),
          "DSTS fan values use the low 16 bits in 100 RPM steps and reject invalid reads");
    FakeDsts atk;
    DstsSampler<FakeDsts> dsts;
    SystemTelemetrySnapshot first;
    dsts.Sample(atk, t, first);
    check(atk.opens == 1 && atk.closes == 1 && atk.reads == 5 && first.cpuTemperatureCelsius == 64 && first.gpuTemperatureCelsius == 54 &&
              first.cpuFanRpm == 5900 && first.gpuFanRpm == 3200 && !first.middleFanRpm,
          "a failed DSTS read releases the handle without discarding the other sensors");
    atk.failMiddle = false;
    SystemTelemetrySnapshot second;
    dsts.Sample(atk, t + std::chrono::seconds(1), second);
    dsts.Sample(atk, t + std::chrono::seconds(2), second);
    check(atk.opens == 2 && atk.closes == 1 && second.middleFanRpm == 0, "DSTS reopens after failure and keeps a working handle");
    FakeDsts unavailable{false};
    DstsSampler<FakeDsts> unavailableDsts;
    SystemTelemetrySnapshot missing;
    unavailableDsts.Sample(unavailable, t, missing);
    unavailableDsts.Sample(unavailable, t + std::chrono::seconds(9), missing);
    check(unavailable.opens == 1 && unavailable.reads == 0 && missing == empty, "an unavailable ATK device backs off without readings");
    unavailableDsts.Sample(unavailable, t + std::chrono::seconds(10), missing);
    check(unavailable.opens == 2, "DSTS retries opening after the backoff");

    AdlPmLog log{};
    log.sensors[23] = {1, 20};
    log.sensors[30] = {1, 13};
    log.sensors[17] = {1, 2};
    bool querySucceeded = false;
    const auto query = [&](int index) { return index == 1 ? std::optional{log} : std::nullopt; };
    check(!ReadAdlGpuWatts(query, 0, true, querySucceeded) && !querySucceeded && ReadAdlGpuWatts(query, 1, true, querySucceeded) == 13 && querySucceeded &&
              ReadAdlGpuWatts(query, 1, false, querySucceeded) == 20,
          "PMLog errors stay missing; iGPU reports GFX watts and dGPU prefers ASIC watts");
    log.sensors[30] = {0, 13};
    log.sensors[23] = {1, -1};
    log.sensors[73] = {1, 42};
    check(!ReadAdlGpuWatts(query, 1, true, querySucceeded) && ReadAdlGpuWatts(query, 1, false, querySucceeded) == 42,
          "unsupported GFX and negative ASIC power are invalid; SOC alone is not GPU power");
    check(TemperatureText(first.cpuTemperatureCelsius) == L"64 °C" && TemperatureText(empty.gpuTemperatureCelsius) == L"--" &&
              FanRpmText(first.cpuFanRpm) == L"5900 RPM" && FanRpmText(second.middleFanRpm) == L"0 RPM" && FanRpmText(first.middleFanRpm) == L"--" &&
              WattsText(empty.gpuWatts) == L"--",
          "hardware readings format with their units and missing values display two dashes");

    FakeNvml noLibrary;
    noLibrary.loaded = false;
    NvmlSampler<FakeNvml> noLibrarySampler;
    SystemTelemetrySnapshot noNvml;
    noLibrarySampler.FillMissing(noLibrary, t, noNvml);
    noLibrarySampler.FillMissing(noLibrary, t + std::chrono::seconds(1), noNvml);
    check(noNvml == empty && noLibrary.loads == 1 && noLibrary.inits == 0, "a missing library leaves GPU readings absent and backs off");
    FakeNvml initFailure;
    initFailure.initialized = false;
    NvmlSampler<FakeNvml> initFailureSampler;
    initFailureSampler.FillMissing(initFailure, t, noNvml);
    check(noNvml == empty && initFailure.inits == 1 && initFailure.counts == 0 && initFailure.closes == 1,
          "failed initialization skips enumeration and releases the library");
    FakeNvml noDevices;
    NvmlSampler<FakeNvml> noDevicesSampler;
    noDevicesSampler.FillMissing(noDevices, t, noNvml);
    check(noNvml == empty && noDevices.counts == 1 && noDevices.handles == 0 && noDevices.closes == 1,
          "no devices leaves GPU readings absent and releases the context");

    FakeNvml cards;
    cards.count = 2;
    cards.gpus[0] = {false, 71, 33100, 40};
    cards.gpus[1] = {true, 63, 22500, 105, 76};
    NvmlSampler<FakeNvml> nvidia;
    SystemTelemetrySnapshot nvidiaOnly;
    nvidia.FillMissing(cards, t, nvidiaOnly);
    check(nvidiaOnly.nvidiaTemperatureCelsius == 63 && nvidiaOnly.nvidiaWatts == 22.5 && nvidiaOnly.nvidiaFanPercent == 105u &&
              nvidiaOnly.nvidiaPercent == 76 && cards.handles == 2,
          "display-active NVIDIA adapter supplies all readings; power converts mW and fan can exceed the nominal 100%");
    check(FullTip(nvidiaOnly).find(L"NVIDIA fan: 105%") != std::wstring::npos && NvmlFanText(0) == L"0%" && NvmlFanText(std::nullopt) == L"--",
          "NVIDIA fan is attributed and uses percent, not RPM");
    cards.gpus[1] = {true, 999, std::numeric_limits<unsigned>::max(), std::numeric_limits<unsigned>::max()};
    nvidia.FillMissing(cards, t + std::chrono::seconds(1), noNvml);
    check(noNvml == empty && FullTip(noNvml).find(L"GPU fan: --") != std::wstring::npos,
          "invalid NVIDIA values stay absent and never fall through to another card");
    cards.gpus[1].displayActive = false;
    NvmlSampler<FakeNvml> muxless;
    SystemTelemetrySnapshot hybrid;
    hybrid.gpuTemperatureCelsius = 54;
    hybrid.gpuWatts = 13;
    muxless.FillMissing(cards, t, hybrid);
    const auto metrics = Metrics(hybrid);
    check(!hybrid.nvidiaTemperatureCelsius && !hybrid.nvidiaWatts && hybrid.nvidiaFanPercent == 40u &&
              std::wstring_view(metrics[1].label) == L"GPU temperature" && metrics[1].value == L"54 °C" &&
              std::wstring_view(metrics[3].label) == L"NVIDIA fan" && metrics[3].value == L"40%" && metrics[6].value == L"13.0 W",
          "muxless fallback fills only missing channels and does not relabel ATK or ADL readings");
    hybrid.gpuFanRpm = 3200;
    hybrid.gpuPercent = 0;
    const auto rpmMetric = Metrics(hybrid)[3];
    check(std::wstring_view(rpmMetric.label) == L"GPU fan" && rpmMetric.value == L"3200 RPM", "ATK fan RPM wins over a NVIDIA fallback");
    const int loads = cards.loads;
    NvmlSampler<FakeNvml> existingReadings;
    existingReadings.FillMissing(cards, t, hybrid);
    check(cards.loads == loads, "complete ATK and ADL readings skip NVML entirely");

    check(LoadPercent(107.5) == 100 && LoadPercent(0.0) == 0 && !LoadPercent(-1.0) && !LoadPercent(std::nullopt),
          "CPU and GPU load clamp boost and preserve missing and valid zero");
    check(CpuGHz(125, 3200) == 4.0 && !CpuGHz(100, 0) && !CpuGHz(std::nullopt, 3200),
          "CPU frequency applies performance percentage and keeps missing values absent");
    GpuEngineLoads engines;
    engines.Add(L"pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_3D", 35);
    engines.Add(L"pid_2_luid_0x0_0x1_phys_0_eng_0_engtype_3D", 40);
    engines.Add(L"pid_3_luid_0x0_0x1_phys_0_eng_1_engtype_Copy", 55);
    engines.Add(L"pid_4_luid_0x0_0x2_phys_0_eng_0_engtype_Compute", 120);
    check(engines.Peak(L"luid_0x0_0x1_phys_0") == 75 && engines.Peak(L"luid_0x0_0x2_phys_0") == 100,
          "GPU engines sum by type and LUID without mixing adapters or engine types");
    GpuEngineLoads nextSample;
    nextSample.Add(L"pid_7_luid_0x0_0x1_phys_0_eng_3_engtype_Copy", 19);
    check(nextSample.Peak(L"luid_0x0_0x1_phys_0") == 19 && !nextSample.Peak(L"luid_0x0_0x2_phys_0"),
          "changed PDH instances replace, not accumulate with, the previous sample");
    const auto emptyMetrics = Metrics(empty);
    check(emptyMetrics[11].value == L"--" && emptyMetrics[12].value == L"--" && emptyMetrics[13].value == L"--" && emptyMetrics[14].value == L"--",
          "all four missing metrics display two dashes");

    if (!failures)
        std::cout << "System telemetry offline checks passed.\n";
    return failures ? 1 : 0;
}
