// Shared snapshots for the system monitor and monitor capsule.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace atrium {

class GpuEngines;

struct SystemTelemetrySnapshot {
    uint64_t sampleId = 0;
    std::optional<int> menuGpuPercent; // busiest engine across all adapters, as in Task Manager
    std::optional<int> cpuPercent, gpuPercent, ramPercent;
    std::optional<double> cpuGHz, ramUsedBytes, ramTotalBytes;
    std::optional<int> nvidiaPercent;
    std::optional<double> diskReadBytesPerSecond, diskWriteBytesPerSecond;
    std::optional<double> netDownBytesPerSecond, netUpBytesPerSecond;
    std::optional<double> gpuDedicatedBytes, gpuSharedBytes;
    std::optional<double> packageWatts; // Energy Meter: RAPL package 0, not GPU or whole-system power.
    std::optional<double> cpuTemperatureCelsius, gpuTemperatureCelsius;
    std::optional<double> cpuFanRpm, gpuFanRpm, middleFanRpm;
    std::optional<double> gpuWatts;
    // Keep NVIDIA fallbacks attributable to one discrete adapter, even on hybrid systems.
    std::optional<double> nvidiaTemperatureCelsius, nvidiaWatts;
    std::optional<unsigned> nvidiaFanPercent;

    bool operator==(const SystemTelemetrySnapshot&) const = default;
};

// Owned by the resident host. UI consumers only read its last completed sample.
class SystemTelemetry {
public:
    static SystemTelemetry& Shared();
    class Demand {
    public:
        explicit Demand(bool detailed = true) : detailed_(detailed) {}
        Demand(const Demand&) = delete;
        Demand& operator=(const Demand&) = delete;
        ~Demand() { Set(false); }
        void Set(bool active);

    private:
        bool active_ = false;
        const bool detailed_;
    };
    void SetNetworkAdapter(const std::wstring& alias); // Called during UI settings application.
    std::shared_ptr<const GpuEngines> Engines() const;
    void Stop(); // Signals the worker; never waits on a telemetry provider.
    // nullopt means a snapshot is being published; present-but-empty means no fresh readings.
    std::optional<SystemTelemetrySnapshot> TryLatest() const;

private:
    SystemTelemetry() = default;
    void Start();
    unsigned demands_ = 0, detailedDemands_ = 0;
    std::wstring networkAdapter_;
    struct State;
    std::shared_ptr<State> state_; // Only the UI thread accesses this member.
};

} // namespace atrium
