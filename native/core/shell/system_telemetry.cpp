#include "shell/system_telemetry.h"
#include "shell/gpu_engines.h"
#include "shell/network_monitor.h"

#include "log.h"
#include "shell/system_telemetry_readings.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <shlobj.h>
#include <dxgi1_2.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace atrium {
namespace {

using Clock = std::chrono::steady_clock;
constexpr DWORD kSampleMs = 1000;
constexpr auto kMaxSampleAge = std::chrono::seconds(3);
constexpr DWORD kFormat = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;

uint64_t FileTimeU64(FILETIME f) { return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

std::optional<double> Value(const PDH_FMT_COUNTERVALUE& value)
{
    return telemetry::CounterValue(value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA, value.doubleValue);
}

// Each provider/metric recovers independently. A missing Energy Meter cannot starve the other counters.
class Counter {
public:
    Counter(const wchar_t* path, bool needsBaseline) : path_(path), needsBaseline_(needsBaseline) {}
    ~Counter() { Close(); }
    Counter(const Counter&) = delete;
    Counter& operator=(const Counter&) = delete;

    std::optional<double> Scalar()
    {
        return Sample([](PDH_HCOUNTER counter) -> std::optional<double> {
            PDH_FMT_COUNTERVALUE value{};
            if (PdhGetFormattedCounterValue(counter, kFormat, nullptr, &value) != ERROR_SUCCESS)
                return std::nullopt;
            return Value(value);
        });
    }

    template<class F> std::optional<double> Array(F reduce)
    {
        return Sample([&](PDH_HCOUNTER counter) -> std::optional<double> {
            DWORD size = 0, count = 0;
            if (PdhGetFormattedCounterArrayW(counter, kFormat, &size, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) || !size)
                return std::nullopt;
            buffer_.resize((size_t(size) + sizeof(uint64_t) - 1) / sizeof(uint64_t));
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data());
            auto status = PdhGetFormattedCounterArrayW(counter, kFormat, &size, &count, items);
            if (status == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
                // Wildcard instances can change between sizing and reading.
                buffer_.resize((size_t(size) + sizeof(uint64_t) - 1) / sizeof(uint64_t));
                items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data());
                status = PdhGetFormattedCounterArrayW(counter, kFormat, &size, &count, items);
            }
            return status == ERROR_SUCCESS ? reduce(items, count) : std::nullopt;
        });
    }

private:
    void Close()
    {
        if (query_)
            PdhCloseQuery(query_);
        query_ = nullptr;
        counter_ = nullptr;
    }

    void RebuildLater()
    {
        Close();
        recovery_.Reset(Clock::now());
    }

    template<class F> std::optional<double> Sample(F read)
    {
        if (!query_) {
            if (!recovery_.CanOpen(Clock::now()))
                return std::nullopt;
            if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS || PdhAddEnglishCounterW(query_, path_, 0, &counter_) != ERROR_SUCCESS) {
                RebuildLater();
                return std::nullopt;
            }
        }
        if (PdhCollectQueryData(query_) != ERROR_SUCCESS) {
            RebuildLater();
            return std::nullopt;
        }
        if (recovery_.Warmup(needsBaseline_))
            return std::nullopt;
        auto value = read(counter_);
        if (recovery_.ReadFailed(value.has_value()))
            RebuildLater();
        return value;
    }

    const wchar_t* path_;
    bool needsBaseline_;
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER counter_ = nullptr;
    telemetry::CounterRecovery recovery_;
    std::vector<uint64_t> buffer_; // aligned for PDH_FMT_COUNTERVALUE_ITEM_W
};

// Enumerate display adapters independently from PDH's per-process wildcard instances.
struct GpuAdapter {
    std::wstring key;
    UINT vendor;
};

std::vector<GpuAdapter> DisplayAdapters()
{
    winrt::com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put()))))
        return {};
    std::vector<GpuAdapter> adapters;
    for (UINT i = 0;; ++i) {
        winrt::com_ptr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, adapter.put())))
            break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            continue;
        wchar_t key[48]{};
        swprintf_s(key, L"luid_0x%08X_0x%08X_phys_0", unsigned(desc.AdapterLuid.HighPart), unsigned(desc.AdapterLuid.LowPart));
        adapters.push_back({key, desc.VendorId});
    }
    return adapters;
}

std::optional<double> AdapterBytes(const PDH_FMT_COUNTERVALUE_ITEM_W* items, DWORD count, std::wstring_view key)
{
    for (DWORD i = 0; i < count; ++i)
        if (items[i].szName && telemetry::GpuEngineLoads::AdapterKey(items[i].szName) == key)
            return Value(items[i].FmtValue);
    return std::nullopt;
}

double BaseCpuMHz()
{
    DWORD mhz = 0, size = sizeof(mhz);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, LR"(HARDWARE\DESCRIPTION\System\CentralProcessor\0)", L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &size) ==
        ERROR_SUCCESS)
        return mhz;
    return 0;
}

class AtkDstsSource {
public:
    ~AtkDstsSource() { Close(); }

    bool Open()
    {
        // The driver's IOCTL requires these access bits; only DSTS is sent.
        handle_ = CreateFileW(LR"(\\.\ATKACPI)", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle_ != INVALID_HANDLE_VALUE;
    }

    void Close()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }

    std::optional<int32_t> Query(uint32_t deviceId)
    {
        uint32_t input[4]{0x53545344, 8, deviceId, 0}; // DSTS, payload size, device ID, unused
        int32_t output[4]{};
        DWORD bytes = 0;
        if (!DeviceIoControl(handle_, 0x0022240C, input, sizeof(input), output, sizeof(output), &bytes, nullptr) || bytes < sizeof(output[0]))
            return std::nullopt;
        return output[0];
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class AdlPowerSource {
public:
    ~AdlPowerSource() { Close(); }

    std::optional<double> Sample()
    {
        if (!context_) {
            if (Clock::now() < retryAt_)
                return std::nullopt;
            if (!Open()) {
                RebuildLater();
                return std::nullopt;
            }
        }
        bool querySucceeded = false;
        for (const auto& [index, integrated] : adapters_) {
            if (const auto watts = telemetry::ReadAdlGpuWatts([this](int id) { return Query(id); }, index, integrated, querySucceeded))
                return watts; // ADL can expose several logical indices for one GPU; don't sum them.
        }
        if (!querySucceeded)
            RebuildLater();
        return std::nullopt;
    }

private:
    // Windows ADL AdapterInfo ABI (ANSI fields, ADL_MAX_PATH = 256).
    struct AdapterInfo {
        int size, index;
        char udid[256];
        int bus, device, function, vendor;
        char adapterName[256], displayName[256];
        int present, exists;
        char driverPath[256], driverPathExt[256], pnp[256];
        int displayIndex;
    };
    static_assert(sizeof(AdapterInfo) == 1572);
    struct Adapter {
        int index;
        bool integrated;
    };

    using AllocFn = void*(WINAPI*)(int);
    using CreateFn = int(WINAPI*)(AllocFn, int, void**);
    using DestroyFn = int(WINAPI*)(void*);
    using CountFn = int(WINAPI*)(void*, int*);
    using InfoFn = int(WINAPI*)(void*, AdapterInfo*, int);
    using FamilyFn = int(WINAPI*)(void*, int, int*, int*);
    using QueryFn = int(WINAPI*)(void*, int, telemetry::AdlPmLog*);

    template<class Fn> Fn Load(const char* name) const { return std::bit_cast<Fn>(GetProcAddress(module_, name)); }
    static void* WINAPI Allocate(int size) { return std::malloc(static_cast<size_t>(size)); }

    bool Open()
    {
        module_ = LoadLibraryExW(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module_)
            return false;
        const auto create = Load<CreateFn>("ADL2_Main_Control_Create");
        destroy_ = Load<DestroyFn>("ADL2_Main_Control_Destroy");
        const auto getCount = Load<CountFn>("ADL2_Adapter_NumberOfAdapters_Get");
        const auto getInfo = Load<InfoFn>("ADL2_Adapter_AdapterInfo_Get");
        const auto getFamily = Load<FamilyFn>("ADL2_Adapter_ASICFamilyType_Get");
        query_ = Load<QueryFn>("ADL2_New_QueryPMLogData_Get");
        if (!create || !destroy_ || !getCount || !getInfo || !getFamily || !query_)
            return false;
        void* context = nullptr;
        if (create(Allocate, 1, &context) != 0 || !context)
            return false;
        context_ = context;
        int count = 0;
        if (getCount(context_, &count) != 0 || count <= 0)
            return false;
        std::vector<AdapterInfo> info(static_cast<size_t>(count));
        for (auto& entry : info)
            entry.size = sizeof(AdapterInfo);
        if (getInfo(context_, info.data(), static_cast<int>(info.size() * sizeof(AdapterInfo))) != 0)
            return false;
        constexpr int discrete = 1 << 0, integrated = 1 << 1, fusion = 1 << 5;
        for (const auto& entry : info) {
            int family = 0, valid = 0;
            if (getFamily(context_, entry.index, &family, &valid) != 0)
                continue;
            if (family & (integrated | fusion))
                adapters_.push_back({entry.index, true});
            else if (family & discrete)
                adapters_.push_back({entry.index, false});
        }
        // In mixed AMD configurations prefer discrete GPU power, like G-Helper.
        std::stable_partition(adapters_.begin(), adapters_.end(), [](const Adapter& adapter) { return !adapter.integrated; });
        return !adapters_.empty();
    }

    std::optional<telemetry::AdlPmLog> Query(int index) const
    {
        telemetry::AdlPmLog log{};
        log.size = sizeof(log);
        return query_(context_, index, &log) == 0 ? std::optional{log} : std::nullopt;
    }

    void Close()
    {
        if (context_)
            destroy_(context_);
        if (module_)
            FreeLibrary(module_);
        context_ = nullptr;
        module_ = nullptr;
        adapters_.clear();
    }

    void RebuildLater()
    {
        Close();
        retryAt_ = Clock::now() + std::chrono::seconds(10);
    }

    HMODULE module_ = nullptr;
    void* context_ = nullptr;
    DestroyFn destroy_ = nullptr;
    QueryFn query_ = nullptr;
    std::vector<Adapter> adapters_;
    Clock::time_point retryAt_ = Clock::time_point::min();
};

class NvmlSource {
public:
    // NVML exposes an opaque device pointer and a C calling convention.
    using Device = struct NvmlDeviceOpaque*;

    ~NvmlSource() { Close(); }

    bool Load()
    {
        module_ = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module_) {
            wchar_t programFiles[MAX_PATH]{};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, SHGFP_TYPE_CURRENT, programFiles))) {
                const std::wstring path = std::wstring(programFiles) + LR"(\NVIDIA Corporation\NVSMI\nvml.dll)";
                module_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            }
        }
        if (!module_)
            return false;
        init_ = LoadExport<LifecycleFn>("nvmlInit_v2");
        shutdown_ = LoadExport<LifecycleFn>("nvmlShutdown");
        count_ = LoadExport<CountFn>("nvmlDeviceGetCount_v2");
        handle_ = LoadExport<HandleFn>("nvmlDeviceGetHandleByIndex_v2");
        displayActive_ = LoadExport<DisplayFn>("nvmlDeviceGetDisplayActive");
        temperature_ = LoadExport<TemperatureFn>("nvmlDeviceGetTemperature");
        power_ = LoadExport<QueryFn>("nvmlDeviceGetPowerUsage");
        fan_ = LoadExport<QueryFn>("nvmlDeviceGetFanSpeed");
        utilization_ = LoadExport<UtilizationFn>("nvmlDeviceGetUtilizationRates");
        return init_ && shutdown_ && count_ && handle_ && (temperature_ || power_ || fan_ || utilization_);
    }

    bool Init() { return initialized_ = init_() == kSuccess; }

    void Close()
    {
        if (initialized_)
            shutdown_();
        if (module_)
            FreeLibrary(module_);
        initialized_ = lost_ = false;
        module_ = nullptr;
    }

    std::optional<unsigned> Count() const
    {
        unsigned count = 0;
        return count_(&count) == kSuccess ? std::optional{count} : std::nullopt;
    }

    std::optional<Device> DeviceAt(unsigned index) const
    {
        Device device = nullptr;
        return handle_(index, &device) == kSuccess && device ? std::optional{device} : std::nullopt;
    }

    bool DisplayActive(Device device) const
    {
        int state = 0;
        return displayActive_ && displayActive_(device, &state) == kSuccess && state == 1;
    }

    std::optional<unsigned> Temperature(Device device)
    {
        unsigned value = 0;
        constexpr int gpuCore = 0; // NVML_TEMPERATURE_GPU
        return temperature_ && Valid(temperature_(device, gpuCore, &value)) ? std::optional{value} : std::nullopt;
    }
    std::optional<unsigned> PowerMilliwatts(Device device) { return Query(power_, device); }
    std::optional<unsigned> FanPercent(Device device) { return Query(fan_, device); }
    std::optional<int> Utilization(Device device)
    {
        UtilizationRates rates{};
        return utilization_ && Valid(utilization_(device, &rates)) ? telemetry::LoadPercent(double(rates.gpu)) : std::nullopt;
    }
    bool DeviceLost() const { return lost_; }

private:
    using LifecycleFn = int(__cdecl*)();
    using CountFn = int(__cdecl*)(unsigned*);
    using HandleFn = int(__cdecl*)(unsigned, Device*);
    using DisplayFn = int(__cdecl*)(Device, int*);
    using TemperatureFn = int(__cdecl*)(Device, int, unsigned*);
    using QueryFn = int(__cdecl*)(Device, unsigned*);
    struct UtilizationRates {
        unsigned gpu, memory;
    };
    using UtilizationFn = int(__cdecl*)(Device, UtilizationRates*);
    static constexpr int kSuccess = 0, kUninitialized = 1, kGpuLost = 15;

    template<class Fn> Fn LoadExport(const char* name) const { return std::bit_cast<Fn>(GetProcAddress(module_, name)); }

    bool Valid(int result)
    {
        lost_ |= result == kGpuLost || result == kUninitialized;
        return result == kSuccess;
    }

    std::optional<unsigned> Query(QueryFn query, Device device)
    {
        unsigned value = 0;
        return query && Valid(query(device, &value)) ? std::optional{value} : std::nullopt;
    }

    HMODULE module_ = nullptr;
    LifecycleFn init_ = nullptr, shutdown_ = nullptr;
    CountFn count_ = nullptr;
    HandleFn handle_ = nullptr;
    DisplayFn displayActive_ = nullptr;
    TemperatureFn temperature_ = nullptr;
    QueryFn power_ = nullptr, fan_ = nullptr;
    UtilizationFn utilization_ = nullptr;
    bool initialized_ = false, lost_ = false;
};

class Sampler {
public:
    SystemTelemetrySnapshot Sample(GpuEngines& gpu, bool detailed)
    {
        SystemTelemetrySnapshot out;
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user)) {
            const uint64_t i = FileTimeU64(idle), total = FileTimeU64(kernel) + FileTimeU64(user);
            if (cpuTotal_ && total > cpuTotal_ && i >= cpuIdle_ && i - cpuIdle_ <= total - cpuTotal_) {
                const double busy = 1.0 - double(i - cpuIdle_) / double(total - cpuTotal_);
                out.cpuPercent = int(std::lround(busy * 100.0));
            }
            cpuIdle_ = i;
            cpuTotal_ = total;
        } else {
            cpuTotal_ = 0;
        }
        if (const auto load = telemetry::LoadPercent(cpuUtility_.Scalar()))
            out.cpuPercent = load;
        out.cpuGHz = telemetry::CpuGHz(cpuPerformance_.Scalar(), cpuBase_.Scalar().value_or(registryBaseMHz_));
        if (MEMORYSTATUSEX ms{sizeof(ms)}; GlobalMemoryStatusEx(&ms)) {
            out.ramPercent = std::clamp(int(ms.dwMemoryLoad), 0, 100);
            out.ramUsedBytes = double(ms.ullTotalPhys - ms.ullAvailPhys);
            out.ramTotalBytes = double(ms.ullTotalPhys);
        }
        telemetry::GpuEngineLoads loads;
        gpu.Open();
        gpu.Read([&](std::wstring_view name, double value) { loads.Add(name, value); });
        out.menuGpuPercent = telemetry::LoadPercent(loads.Peak());
        if (!detailed)
            return out;
        out.diskReadBytesPerSecond = diskRead_.Scalar();
        out.diskWriteBytesPerSecond = diskWrite_.Scalar();
        out.packageWatts = telemetry::PackageWatts(package_.Scalar());
        const auto now = Clock::now();
        dsts_.Sample(atk_, now, out);
        out.gpuWatts = adl_.Sample();
        if (now >= adaptersRefreshAt_) {
            adapters_ = DisplayAdapters();
            adaptersRefreshAt_ = now + std::chrono::seconds(10);
        }
        const UINT vendor = out.gpuWatts ? 0x1002u : 0x10deu;
        const auto device = std::ranges::find(adapters_, vendor, &GpuAdapter::vendor);
        const auto matches = std::ranges::count(adapters_, vendor, &GpuAdapter::vendor);
        // Without an exact cross-API match, never pair an arbitrary same-vendor GPU with ADL/NVML.
        if (matches == 1)
            SampleGpuCounters(device->key, loads, out);
        else if (matches == 0 && !out.gpuWatts && !adapters_.empty())
            SampleGpuCounters(adapters_.front().key, loads, out);
        const bool allowNvmlLoad = !out.gpuWatts && (matches > 0 || adapters_.empty());
        nvmlSampler_.FillMissing(nvml_, now, out, allowNvmlLoad);
        if (!out.gpuPercent)
            out.gpuPercent = out.nvidiaPercent;
        return out;
    }

private:
    void SampleGpuCounters(std::wstring_view key, const telemetry::GpuEngineLoads& loads, SystemTelemetrySnapshot& out)
    {
        out.gpuPercent = telemetry::LoadPercent(loads.Peak(key));
        const auto bytes = [&](auto* items, DWORD count) { return AdapterBytes(items, count, key); };
        out.gpuDedicatedBytes = gpuDedicated_.Array(bytes);
        out.gpuSharedBytes = gpuShared_.Array(bytes);
    }

    Counter cpuUtility_{LR"(\Processor Information(_Total)\% Processor Utility)", true};
    Counter cpuPerformance_{LR"(\Processor Information(_Total)\% Processor Performance)", true};
    Counter cpuBase_{LR"(\Processor Information(_Total)\Processor Frequency)", false};
    const double registryBaseMHz_ = BaseCpuMHz();
    std::vector<GpuAdapter> adapters_;
    Clock::time_point adaptersRefreshAt_ = Clock::time_point::min();
    Counter diskRead_{L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec", true};
    Counter diskWrite_{L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec", true};
    Counter gpuDedicated_{L"\\GPU Adapter Memory(*)\\Dedicated Usage", false};
    Counter gpuShared_{L"\\GPU Adapter Memory(*)\\Shared Usage", false};
    Counter package_{L"\\Energy Meter(RAPL_Package0_PKG)\\Power", true};
    AtkDstsSource atk_;
    telemetry::DstsSampler<AtkDstsSource> dsts_;
    AdlPowerSource adl_;
    NvmlSource nvml_;
    telemetry::NvmlSampler<NvmlSource> nvmlSampler_;
    uint64_t cpuIdle_ = 0, cpuTotal_ = 0;
};

} // namespace

struct SystemTelemetry::State {
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::mutex snapshotMutex;
    SystemTelemetrySnapshot latest;
    std::wstring networkAdapter;
    std::atomic<bool> detailed{false};
    std::shared_ptr<GpuEngines> engines = std::make_shared<GpuEngines>();
    Clock::time_point sampledAt{};

    ~State()
    {
        if (stop)
            CloseHandle(stop);
    }

    void Run()
    {
        Sampler sampler;
        NetworkMonitor network;
        network.SetActive(true);
        network.SetCapsuleSelection();
        uint64_t sampleId = 0;
        while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
            const auto started = Clock::now();
            const bool full = detailed;
            auto snapshot = sampler.Sample(*engines, full);
            snapshot.sampleId = ++sampleId;
            if (full) {
                {
                    std::scoped_lock lock(snapshotMutex);
                    network.SetPreferred(networkAdapter);
                }
                network.Sample();
                snapshot.netDownBytesPerSecond = network.CapsuleDownBps();
                snapshot.netUpBytesPerSecond = network.CapsuleUpBps();
            }
            {
                std::scoped_lock lock(snapshotMutex);
                latest = snapshot;
                sampledAt = started;
            }
            if (WaitForSingleObject(stop, kSampleMs) != WAIT_TIMEOUT)
                break;
        }
    }
};

SystemTelemetry& SystemTelemetry::Shared()
{
    static SystemTelemetry telemetry;
    return telemetry;
}

void SystemTelemetry::Demand::Set(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    auto& telemetry = Shared();
    if (detailed_) {
        if (active)
            ++telemetry.detailedDemands_;
        else
            --telemetry.detailedDemands_;
    }
    if (active) {
        if (++telemetry.demands_ == 1)
            telemetry.Start();
    } else if (--telemetry.demands_ == 0) {
        telemetry.Stop();
    }
    if (telemetry.state_)
        telemetry.state_->detailed = telemetry.detailedDemands_ != 0;
}

void SystemTelemetry::Start()
{
    if (state_)
        return;
    auto state = std::make_shared<State>();
    state->networkAdapter = networkAdapter_;
    state->detailed = detailedDemands_ != 0;
    if (!state->stop) {
        Log(L"telemetry: could not create stop event (%lu)", GetLastError());
        return;
    }
    // The system pool owns a state reference. The worker cannot outlive its data,
    // and the UI need not join a provider that is blocked during shutdown.
    auto job = std::make_unique<std::shared_ptr<State>>(state);
    auto callback = [](PTP_CALLBACK_INSTANCE instance, void* data) {
        const std::unique_ptr<std::shared_ptr<State>> running(static_cast<std::shared_ptr<State>*>(data));
        CallbackMayRunLong(instance);
        (*running)->Run();
    };
    if (!TrySubmitThreadpoolCallback(callback, job.get(), nullptr)) {
        Log(L"telemetry: could not start worker (%lu)", GetLastError());
        return;
    }
    [[maybe_unused]] auto* ownedByWorker = job.release();
    state_ = std::move(state);
}

void SystemTelemetry::SetNetworkAdapter(const std::wstring& alias)
{
    networkAdapter_ = alias;
    if (!state_)
        return;
    std::scoped_lock lock(state_->snapshotMutex);
    state_->networkAdapter = alias;
}

std::shared_ptr<const GpuEngines> SystemTelemetry::Engines() const { return state_ ? state_->engines : nullptr; }

void SystemTelemetry::Stop()
{
    if (state_) {
        SetEvent(state_->stop);
        state_.reset();
    }
}

std::optional<SystemTelemetrySnapshot> SystemTelemetry::TryLatest() const
{
    if (!state_)
        return SystemTelemetrySnapshot{};
    // Never wait on the worker, even during the short publication lock.
    std::unique_lock lock(state_->snapshotMutex, std::try_to_lock);
    if (!lock)
        return std::nullopt;
    if (Clock::now() - state_->sampledAt > kMaxSampleAge)
        return SystemTelemetrySnapshot{};
    return state_->latest;
}

} // namespace atrium
