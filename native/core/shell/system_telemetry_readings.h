// Validate and normalize system counters and optional vendor readings.
#pragma once

#include "shell/system_telemetry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace atrium::telemetry {

inline std::optional<double> CounterValue(bool valid, double value)
{
    return valid && std::isfinite(value) && value >= 0.0 ? std::optional{value} : std::nullopt;
}

inline std::optional<double> PackageWatts(std::optional<double> milliwatts) { return milliwatts ? std::optional{*milliwatts / 1000.0} : std::nullopt; }

// DSTS transport returns the first response word only after a complete read.
inline std::optional<double> DstsTemperature(std::optional<int32_t> word)
{
    if (!word || *word < 65537 || *word > 65660)
        return std::nullopt;
    return double(*word - 65536);
}

inline std::optional<double> DstsFanRpm(std::optional<int32_t> word)
{
    if (!word)
        return std::nullopt;
    const auto speed = static_cast<uint32_t>(*word) & 0xFFFFu;
    return speed <= 120 ? std::optional{double(speed * 100)} : std::nullopt;
}

// Source supplies Open(), Close(), and Query(deviceId). Keep the other channels in a
// batch usable when only one ID fails (e.g. notebooks without a middle fan).
template<class Source> class DstsSampler {
public:
    using Clock = std::chrono::steady_clock;

    void Sample(Source& source, Clock::time_point now, SystemTelemetrySnapshot& out)
    {
        if (!open_) {
            if (now < retryAt_)
                return;
            if (!source.Open()) {
                retryAt_ = now + std::chrono::seconds(10);
                return;
            }
            open_ = true;
        }
        bool failed = false;
        const auto query = [&](uint32_t id) {
            const auto word = source.Query(id);
            failed |= !word.has_value();
            return word;
        };
        out.cpuTemperatureCelsius = DstsTemperature(query(0x00120094));
        out.gpuTemperatureCelsius = DstsTemperature(query(0x00120097));
        out.cpuFanRpm = DstsFanRpm(query(0x00110013));
        out.gpuFanRpm = DstsFanRpm(query(0x00110014));
        out.middleFanRpm = DstsFanRpm(query(0x00110031));
        if (failed) {
            source.Close();
            open_ = false;
        }
    }

private:
    bool open_ = false;
    Clock::time_point retryAt_ = Clock::time_point::min();
};

// ADL SDK PMLog output layout; the driver fills the support bit and watt value per sensor.
struct AdlPmLog {
    int32_t size;
    struct Sensor {
        int32_t supported, value;
    };
    std::array<Sensor, 256> sensors;
};
static_assert(sizeof(AdlPmLog) == 2052);

inline std::optional<double> AdlGpuWatts(const AdlPmLog& log, bool integrated)
{
    constexpr unsigned gfx = 30, asic = 23, board = 73;
    const auto read = [&](unsigned id) -> std::optional<double> {
        const auto [supported, value] = log.sensors[id];
        return supported && value > 0 ? std::optional{double(value)} : std::nullopt;
    };
    if (integrated)
        return read(gfx); // ASIC includes the rest of the APU; SOC is also a separate rail.
    if (const auto power = read(asic))
        return power;
    if (const auto power = read(gfx))
        return power;
    return read(board);
}

// Query(adapterIndex) may be supplied by the native ADL library or an offline test.
template<class Query> std::optional<double> ReadAdlGpuWatts(Query query, int adapterIndex, bool integrated, bool& querySucceeded)
{
    const auto log = query(adapterIndex);
    querySucceeded |= log.has_value();
    return log ? AdlGpuWatts(*log, integrated) : std::nullopt;
}

// Source supplies the NVML library lifecycle, enumeration, and individual queries.
// Select one adapter before sampling; a missing metric never comes from a second card.
template<class Source> class NvmlSampler {
public:
    using Clock = std::chrono::steady_clock;
    using Device = typename Source::Device;

    void FillMissing(Source& source, Clock::time_point now, SystemTelemetrySnapshot& out, bool allowLoad = true)
    {
        if (out.gpuTemperatureCelsius && out.gpuWatts && out.gpuFanRpm && (!allowLoad || out.gpuPercent))
            return;
        if (!device_) {
            if (now < retryAt_)
                return;
            if (source.Load() && source.Init())
                device_ = Select(source);
            if (!device_) {
                Reset(source, now);
                return;
            }
        }
        if (!out.gpuTemperatureCelsius) {
            if (const auto temp = source.Temperature(*device_); temp && *temp <= 125)
                out.nvidiaTemperatureCelsius = double(*temp);
        }
        if (!out.gpuWatts) {
            if (const auto power = source.PowerMilliwatts(*device_); ValidReading(power))
                out.nvidiaWatts = *power / 1000.0;
        }
        if (!out.gpuFanRpm) {
            if (const auto fan = source.FanPercent(*device_); ValidReading(fan))
                out.nvidiaFanPercent = *fan; // NVML allows values above the nominal 100% speed.
        }
        if (allowLoad && !out.gpuPercent)
            out.nvidiaPercent = source.Utilization(*device_);
        if (source.DeviceLost())
            Reset(source, now);
    }

private:
    static bool ValidReading(std::optional<unsigned> value) { return value && *value != std::numeric_limits<unsigned>::max(); }

    static std::optional<Device> Select(Source& source)
    {
        const auto count = source.Count();
        if (!count)
            return std::nullopt;
        std::optional<Device> first;
        for (unsigned index = 0; index < *count; ++index) {
            const auto device = source.DeviceAt(index);
            if (!device)
                continue;
            if (source.DisplayActive(*device))
                return device;
            if (!first)
                first = device;
        }
        // Hybrid/muxless laptops can render on a dGPU with no active output of its own.
        return first;
    }

    void Reset(Source& source, Clock::time_point now)
    {
        source.Close();
        device_.reset();
        retryAt_ = now + std::chrono::seconds(10);
    }

    std::optional<Device> device_;
    Clock::time_point retryAt_ = Clock::time_point::min();
};

inline std::optional<int> LoadPercent(std::optional<double> value)
{
    return value && std::isfinite(*value) && *value >= 0 ? std::optional{int(std::lround(std::min(*value, 100.0)))} : std::nullopt;
}

inline std::optional<double> CpuGHz(std::optional<double> performance, double baseMHz)
{
    return performance && std::isfinite(*performance) && *performance > 0 && baseMHz > 0 ? std::optional{*performance * (baseMHz / 100000.0)} : std::nullopt;
}

class GpuEngineLoads {
public:
    void Add(std::wstring_view name, double percent)
    {
        const auto luid = AdapterKey(name);
        const auto type = name.find(L"engtype_");
        if (!luid.empty() && type != name.npos)
            loads_[std::wstring(luid)][std::wstring(name.substr(type))] += percent;
    }

    static std::wstring_view AdapterKey(std::wstring_view name)
    {
        const auto start = name.find(L"luid_");
        const auto phys = name.find(L"_phys_", start);
        if (start == name.npos || phys == name.npos)
            return {};
        const auto end = name.find(L'_', phys + 6);
        return name.substr(start, end == name.npos ? end : end - start);
    }

    std::optional<double> Peak(std::wstring_view adapter) const
    {
        const auto it = loads_.find(adapter);
        if (it == loads_.end())
            return std::nullopt;
        double peak = 0;
        for (const auto& [_, load] : it->second)
            peak = std::max(peak, load);
        return std::min(peak, 100.0);
    }

    std::optional<double> Peak() const
    {
        std::optional<double> peak;
        for (const auto& [adapter, _] : loads_)
            if (const auto value = Peak(adapter); value && (!peak || *value > *peak))
                peak = value;
        return peak;
    }

private:
    std::map<std::wstring, std::map<std::wstring, double>, std::less<>> loads_;
};

class CounterRecovery {
public:
    using Clock = std::chrono::steady_clock;

    bool CanOpen(Clock::time_point now) const { return now >= retryAt_; }
    bool Warmup(bool needsBaseline)
    {
        const bool warmup = needsBaseline && !collected_;
        collected_ = true;
        return warmup;
    }
    bool ReadFailed(bool valid)
    {
        failures_ = valid ? 0 : failures_ + 1;
        return failures_ >= 3;
    }
    void Reset(Clock::time_point now)
    {
        retryAt_ = now + std::chrono::seconds(10);
        collected_ = false;
        failures_ = 0;
    }

private:
    Clock::time_point retryAt_ = Clock::time_point::min();
    unsigned failures_ = 0;
    bool collected_ = false;
};

} // namespace atrium::telemetry
