// Named-pipe endpoint for Atrium.Settings (docs/SETTINGS-PROTOCOL.md).
// One client at a time; previews only change memory, commit writes the file,
// and a client that disconnects without committing has its preview reverted.
#pragma once

#include "host_messages.h"
#include "settings.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <winrt/Windows.Data.Json.h>

namespace atrium {

std::wstring SettingsPipeName();
class TrayModel;
struct TrayIcon;
namespace tray {
enum class Zone;
}

// The system telemetry the settings app reads for the monitor capsule page's live values. Filled
// on the UI thread by the host window (WM_ATRIUM_MONITOR_LIVE) so the sampler only runs while the
// page is visible.
struct MonitorLiveSnapshot {
    bool answered = false;
    std::optional<double> cpuTemperatureCelsius, gpuTemperatureCelsius, nvidiaTemperatureCelsius, cpuFanRpm, gpuFanRpm, middleFanRpm;
    std::optional<unsigned> nvidiaFanPercent;
    std::optional<double> packageWatts, gpuWatts, nvidiaWatts;
    std::optional<double> diskReadBytesPerSecond, diskWriteBytesPerSecond, gpuDedicatedBytes, gpuSharedBytes;
    std::optional<int> cpuPercent, ramPercent, gpuPercent;
    std::optional<double> cpuGHz, netDownBytesPerSecond, netUpBytesPerSecond;
};

class SettingsServer {
public:
    SettingsServer(HWND host, const Settings& saved, std::wstring pipeName = {}, std::wstring settingsPath = {},
                   std::function<void(bool)> onAutoUpdateCommitted = {}, const TrayModel* tray = nullptr);
    ~SettingsServer();
    SettingsServer(const SettingsServer&) = delete;
    SettingsServer& operator=(const SettingsServer&) = delete;

    Settings Current();
    Settings Saved();
    bool Ready() const { return ready_.load(); }
    // A change made by the core itself (e.g. pinning from the bar's menu):
    // applied to the saved settings and to the current preview, then written.
    bool Modify(const std::function<void(Settings&)>& change);
    // Revalidate the drag against the newest tray snapshot and apply it to both settings views.
    bool MoveTrayIcon(const TrayIcon& source, tray::Zone to, const TrayIcon* before = nullptr);
    // The apps Launchpad chose for a pick-apps request (`reply`: the pick-result answer). UI thread.
    void FinishPick(uint64_t id, std::string reply);
    // The options sent with the widget message being handled (JSON; empty: none). UI thread.
    std::wstring TakeWidgetOptions();

private:
    void Run();
    void Serve(HANDLE pipe);
    std::string Handle(const std::string& request);
    std::optional<std::string> HandleWidget(const std::wstring& op, const winrt::Windows::Data::Json::JsonObject& o);
    std::string TrayApps();
    // The system telemetry the monitor capsule page shows as live values; `active` keeps the sampler
    // running while the page is visible and lets it rest afterwards (handled on the UI thread).
    std::string MonitorMetrics(bool active);
    std::optional<std::string> HandlePick(const std::wstring& op, const winrt::Windows::Data::Json::JsonObject& o);
    bool ModifyChecked(const std::function<bool(Settings&)>& change);
    void SetCurrent(const Settings& s);
    bool Save(const Settings& s, std::wstring* warning = nullptr, std::wstring* error = nullptr) const;
    std::wstring EffectiveSettingsPath() const;

    HWND host_;
    std::wstring pipeName_;
    std::wstring settingsPath_;
    std::wstring instanceId_;
    // txn_: one change at a time, from reading the settings to writing the
    // file (the pipe's thread and the UI thread's Modify); lock_ guards the fields.
    std::mutex txn_, lock_;
    Settings saved_, current_;
    std::function<void(bool)> onAutoUpdateCommitted_;
    const TrayModel* tray_; // read-only snapshot; outlives this server
    uint64_t revision_ = 1;
    HANDLE quit_;
    std::atomic_bool ready_ = false;
    // pick-apps: each pick's answer once Launchpad has one (nullopt meanwhile), until asked for.
    std::mutex pickLock_;
    uint64_t pickSeq_ = 0;
    std::map<uint64_t, std::optional<std::string>> picks_;
    std::mutex widgetLock_;
    std::wstring widgetOptions_;
    std::thread thread_;
};

} // namespace atrium
