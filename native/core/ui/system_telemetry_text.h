// The menu bar's telemetry text: rates, percentages, abbreviations and the hover tip.
#pragma once

#include "localization.h"
#include "shell/system_telemetry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <iterator>
#include <optional>
#include <string>

namespace atrium::telemetry {

inline std::wstring PercentText(std::optional<int> percent) { return percent ? std::to_wstring(*percent) + L"%" : L"--"; }

inline std::wstring WattsText(std::optional<double> watts)
{
    if (!watts)
        return L"--";
    wchar_t text[32]{};
    std::swprintf(text, sizeof(text) / sizeof(*text), L"%.1f W", *watts);
    return text;
}

inline std::wstring TemperatureText(std::optional<double> celsius) { return celsius ? std::to_wstring(static_cast<int>(*celsius)) + L" °C" : L"--"; }

inline std::wstring FanRpmText(std::optional<double> rpm) { return rpm ? std::to_wstring(static_cast<int>(*rpm)) + L" RPM" : L"--"; }

inline std::wstring NvmlFanText(std::optional<unsigned> percent) { return percent ? std::to_wstring(*percent) + L"%" : L"--"; }

inline std::wstring MemoryText(std::optional<double> bytes)
{
    if (!bytes)
        return L"--";
    constexpr double kMiB = 1024.0 * 1024.0, kGiB = 1024.0 * kMiB;
    wchar_t text[32]{};
    if (*bytes < kMiB)
        std::swprintf(text, sizeof(text) / sizeof(*text), L"%.0f KiB", *bytes / 1024.0);
    else if (*bytes < kGiB)
        std::swprintf(text, sizeof(text) / sizeof(*text), L"%.1f MiB", *bytes / kMiB);
    else
        std::swprintf(text, sizeof(text) / sizeof(*text), L"%.1f GiB", *bytes / kGiB);
    return text;
}

inline std::wstring FormatNetRate(double bps)
{
    wchar_t b[24] = {};
    const double v = std::max(0.0, bps);
    if (v < 1024.0) {
        std::swprintf(b, std::size(b), L"%d B/s", int(std::lround(v)));
    } else if (v < 1024.0 * 1024.0) {
        const double kb = v / 1024.0;
        std::swprintf(b, std::size(b), kb >= 100.0 ? L"%.0f KB/s" : L"%.1f KB/s", kb);
    } else if (v < 1024.0 * 1024.0 * 1024.0) {
        const double mb = v / (1024.0 * 1024.0);
        std::swprintf(b, std::size(b), mb >= 100.0 ? L"%.0f MB/s" : L"%.1f MB/s", mb);
    } else {
        const double gb = v / (1024.0 * 1024.0 * 1024.0);
        std::swprintf(b, std::size(b), gb >= 100.0 ? L"%.0f GB/s" : L"%.1f GB/s", gb);
    }
    return b;
}

inline std::wstring NetworkRateText(std::optional<double> rate, std::wstring_view unit)
{
    if (!rate)
        return L"--";
    if (*rate == 0 || (unit != L"kb" && unit != L"mb"))
        return FormatNetRate(*rate);
    const bool kb = unit == L"kb";
    const double value = *rate / (kb ? 1024.0 : 1048576.0);
    wchar_t text[32]{};
    std::swprintf(text, std::size(text), kb ? L"%.1f KB/s" : L"%.1f MB/s", value);
    return text;
}

inline std::wstring CpuFrequencyText(std::optional<double> ghz)
{
    if (!ghz)
        return L"--";
    wchar_t text[32]{};
    std::swprintf(text, std::size(text), L"%.2f GHz", *ghz);
    return text;
}

inline std::wstring RamUsageText(const SystemTelemetrySnapshot& s)
{
    if (!s.ramUsedBytes || !s.ramTotalBytes)
        return PercentText(s.ramPercent);
    constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
    wchar_t text[48]{};
    std::swprintf(text, std::size(text), L"%.1f / %.1f GB", *s.ramUsedBytes / kGiB, *s.ramTotalBytes / kGiB);
    return PercentText(s.ramPercent) + L" (" + text + L")";
}

struct MetricText {
    const wchar_t* label;
    std::wstring value;
};

// Order is the persisted monitorCapsuleItems bit order.
inline std::array<MetricText, 17> Metrics(const SystemTelemetrySnapshot& s, std::wstring_view networkUnit = L"auto")
{
    const auto rate = [](std::optional<double> value) { return value ? FormatNetRate(*value) : std::wstring(L"--"); };
    return {{{Tr(L"CPU temperature"), TemperatureText(s.cpuTemperatureCelsius)},
             !s.gpuTemperatureCelsius && s.nvidiaTemperatureCelsius ? MetricText{Tr(L"NVIDIA temperature"), TemperatureText(s.nvidiaTemperatureCelsius)} :
                                                                      MetricText{Tr(L"GPU temperature"), TemperatureText(s.gpuTemperatureCelsius)},
             {Tr(L"CPU fan"), FanRpmText(s.cpuFanRpm)},
             !s.gpuFanRpm && s.nvidiaFanPercent ? MetricText{Tr(L"NVIDIA fan"), NvmlFanText(s.nvidiaFanPercent)} :
                                                  MetricText{Tr(L"GPU fan"), FanRpmText(s.gpuFanRpm)},
             {Tr(L"Middle fan"), FanRpmText(s.middleFanRpm)},
             {Tr(L"CPU package power (RAPL)"), WattsText(s.packageWatts)},
             !s.gpuWatts && s.nvidiaWatts ? MetricText{Tr(L"NVIDIA power"), WattsText(s.nvidiaWatts)} : MetricText{Tr(L"GPU power"), WattsText(s.gpuWatts)},
             {Tr(L"Disk read"), rate(s.diskReadBytesPerSecond)},
             {Tr(L"Disk write"), rate(s.diskWriteBytesPerSecond)},
             {Tr(L"Dedicated GPU memory"), MemoryText(s.gpuDedicatedBytes)},
             {Tr(L"Shared GPU memory"), MemoryText(s.gpuSharedBytes)},
             {Tr(L"CPU load"), PercentText(s.cpuPercent)},
             {Tr(L"CPU frequency"), CpuFrequencyText(s.cpuGHz)},
             {Tr(L"Memory usage"), PercentText(s.ramPercent)},
             {s.nvidiaPercent ? Tr(L"NVIDIA load") : Tr(L"GPU load"), PercentText(s.gpuPercent)},
             {Tr(L"Download speed"), NetworkRateText(s.netDownBytesPerSecond, networkUnit)},
             {Tr(L"Upload speed"), NetworkRateText(s.netUpBytesPerSecond, networkUnit)}}};
}

inline std::wstring FullTip(const SystemTelemetrySnapshot& snapshot, std::wstring_view networkUnit = L"auto")
{
    const auto metrics = Metrics(snapshot, networkUnit);
    constexpr size_t order[]{7, 8, 9, 10, 5, 0, 1, 2, 3, 4, 6, 11, 12, 13, 14, 15, 16};
    std::wstring text;
    for (const size_t i : order) {
        if (!text.empty())
            text += L'\n';
        text += metrics[i].label;
        text += L": ";
        text += i == 13 ? RamUsageText(snapshot) : metrics[i].value;
    }
    return text;
}

} // namespace atrium::telemetry
