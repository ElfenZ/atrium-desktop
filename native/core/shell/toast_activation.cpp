#include "shell/toast_activation.h"

#include "shell/notification_inbox.h"
#include "shell/process_integrity.h"

#include <windows.h>
#include <notificationactivationcallback.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.UI.Notifications.h>

#include <atomic>
#include <cwctype>

namespace atrium {
namespace {

constexpr std::wstring_view kSnippingTool = L"Microsoft.ScreenSketch_8wekyb3d8bbwe!App";
std::atomic_flag activationBusy;

struct ActivationJob {
    ActivationJob(std::shared_ptr<NotificationInbox> inbox, UINT msg, uint64_t id, ToastActivationWork action)
        : session(std::move(inbox)),
          work(std::move(action)),
          message(msg),
          cardId(id)
    {
    }

    bool CanContinue() const { return !session->Stopped() && !reported.load() && GetTickCount64() < deadline; }

    void Report(ToastActivationResult result)
    {
        if (!reported.exchange(true))
            session->Signal(message, WPARAM(cardId), static_cast<LPARAM>(result));
    }

    static void CALLBACK Expire(PTP_CALLBACK_INSTANCE, void* data, PTP_TIMER)
    {
        static_cast<ActivationJob*>(data)->Report(ToastActivationResult::Indeterminate);
    }

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE instance, void* data, PTP_WORK task)
    {
        std::unique_ptr<ActivationJob> running(static_cast<ActivationJob*>(data));
        CallbackMayRunLong(instance);
        const ToastCanContinue canContinue = [&] { return running->CanContinue(); };
        const auto result = canContinue() ? running->work(canContinue) : ToastActivationResult::Indeterminate;
        running->Report(canContinue() ? result : ToastActivationResult::Indeterminate);
        // A timed-out call still owns the slot until it has actually returned.
        SetThreadpoolTimer(running->timer, nullptr, 0, 0);
        WaitForThreadpoolTimerCallbacks(running->timer, TRUE);
        CloseThreadpoolTimer(running->timer);
        CloseThreadpoolWork(task);
        running.reset();
        activationBusy.clear();
    }

    std::shared_ptr<NotificationInbox> session;
    ToastActivationWork work;
    UINT message;
    uint64_t cardId;
    ULONGLONG deadline = 0;
    PTP_TIMER timer = nullptr;
    std::atomic<bool> reported{false};
};

const wchar_t* BrowserShortcut(std::wstring_view appId)
{
    if (appId == L"MSEdge")
        return L"Microsoft Edge.lnk";
    if (appId == L"Chrome")
        return L"Google Chrome.lnk";
    return nullptr;
}

// Only read the installed browser's own notification activator. No executable, class
// ID or command line is taken from the notification.
bool ShortcutActivator(REFKNOWNFOLDERID folder, const wchar_t* shortcut, const std::wstring& appId, GUID& clsid)
{
    PWSTR dir = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, nullptr, &dir)))
        return false;
    const std::wstring path = std::wstring(dir) + L"\\" + shortcut;
    CoTaskMemFree(dir);
    winrt::com_ptr<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(store.put()))))
        return false;
    PROPVARIANT id{}, activator{};
    const bool ok = SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &id)) && id.vt == VT_LPWSTR && id.pwszVal && appId == id.pwszVal &&
                    SUCCEEDED(store->GetValue(PKEY_AppUserModel_ToastActivatorCLSID, &activator)) && SUCCEEDED(PropVariantToGUID(activator, &clsid));
    PropVariantClear(&activator);
    PropVariantClear(&id);
    return ok;
}

ToastActivationResult ActivateBrowser(const std::wstring& appId, const std::wstring& launch, const ToastCanContinue& canContinue)
{
    const wchar_t* shortcut = BrowserShortcut(appId);
    GUID clsid{};
    if (!shortcut || IsElevatedProcess() ||
        (!ShortcutActivator(FOLDERID_CommonPrograms, shortcut, appId, clsid) && !ShortcutActivator(FOLDERID_Programs, shortcut, appId, clsid)))
        return ToastActivationResult::Rejected;
    winrt::com_ptr<INotificationActivationCallback> callback;
    if (!canContinue())
        return ToastActivationResult::Indeterminate;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(callback.put()))))
        return ToastActivationResult::Rejected;
    if (!canContinue())
        return ToastActivationResult::Indeterminate;
    return callback->Activate(appId.c_str(), launch.c_str(), nullptr, 0) == S_OK ? ToastActivationResult::Activated : ToastActivationResult::Indeterminate;
}

bool IsSnipEdit(std::wstring_view launch)
{
    if (!launch.starts_with(L"ms-screensketch:edit?"))
        return false;
    // Older versions use a shared access token. Current versions can supply a
    // saved image instead. Never forward remote paths to the protocol handler.
    const winrt::Windows::Foundation::Uri uri(launch);
    bool hasImage = false;
    for (const auto& pair : uri.QueryParsed()) {
        const auto name = pair.Name();
        const auto value = pair.Value();
        if (name == L"sharedAccessToken" && !value.empty())
            hasImage = true;
        if (name == L"filePath") {
            const std::wstring_view path(value);
            if (path.size() < 4 || path.substr(1, 2) != L":\\" || !iswalpha(path.front()) ||
                GetDriveTypeW(std::wstring(path.substr(0, 3)).c_str()) != DRIVE_FIXED)
                return false;
            hasImage = true;
        }
    }
    return hasImage;
}

} // namespace

bool SupportsToastActivation(std::wstring_view appId) { return appId == kSnippingTool || BrowserShortcut(appId); }

std::wstring ToastLaunchArgument(std::wstring_view appId, std::wstring_view xml)
{
    if (xml.empty() || !SupportsToastActivation(appId))
        return {};
    try {
        winrt::Windows::Data::Xml::Dom::XmlDocument doc;
        doc.LoadXml(xml);
        const auto toast = doc.DocumentElement();
        if (!toast || toast.TagName() != L"toast")
            return {};
        std::wstring launch(toast.GetAttribute(L"launch"));
        const auto type = toast.GetAttribute(L"activationType");
        if (appId == kSnippingTool)
            return type == L"protocol" && IsSnipEdit(launch) ? launch : std::wstring{};
        // Chromium uses 0 for a click on the toast body. Leave button and protocol
        // actions to Windows. Pass the opaque profile/notification ID back unchanged.
        if ((type.empty() || type == L"foreground") && launch.starts_with(L"0|") && launch.find_first_of(L"\"\r\n") == std::wstring::npos)
            return launch;
    } catch (const winrt::hresult_error&) {
        // Malformed or unsupported XML/URI. The card still has its normal action.
    }
    return {};
}

ToastActivationResult ActivateToast(const std::wstring& dbPath, const ToastClick& click, const ToastCanContinue& canContinue)
{
    bool dispatched = false;
    try {
        const auto listener = winrt::Windows::UI::Notifications::Management::UserNotificationListener::Current();
        const auto live = listener.GetNotification(click.externalId);
        if (!live || live.CreationTime().time_since_epoch().count() != click.created)
            return ToastActivationResult::Rejected;
        const auto app = live.AppInfo();
        if (!app || app.AppUserModelId() != click.appId)
            return ToastActivationResult::Rejected;
        const auto launch = ToastLaunchArgument(click.appId, ReadWpnToastXml(dbPath, click));
        if (launch.empty())
            return ToastActivationResult::Rejected;
        if (click.appId != kSnippingTool)
            return ActivateBrowser(click.appId, launch, canContinue);
        winrt::Windows::System::LauncherOptions options;
        options.TargetApplicationPackageFamilyName(L"Microsoft.ScreenSketch_8wekyb3d8bbwe");
        const winrt::Windows::Foundation::Uri uri(launch);
        if (!canContinue())
            return ToastActivationResult::Indeterminate;
        dispatched = true;
        return winrt::Windows::System::Launcher::LaunchUriAsync(uri, options).get() ? ToastActivationResult::Activated : ToastActivationResult::Rejected;
    } catch (const winrt::hresult_error&) {
        return dispatched ? ToastActivationResult::Indeterminate : ToastActivationResult::Rejected;
    }
}

ToastActivationRequest StartToastActivation(std::shared_ptr<NotificationInbox> session, UINT message, uint64_t cardId, ToastActivationWork work,
                                            DWORD timeoutMs)
{
    if (!session->StopEvent() || session->Stopped())
        return ToastActivationRequest::Unavailable;
    if (activationBusy.test_and_set())
        return ToastActivationRequest::Busy;

    auto job = std::make_unique<ActivationJob>(std::move(session), message, cardId, std::move(work));
    job->timer = CreateThreadpoolTimer(ActivationJob::Expire, job.get(), nullptr);
    const PTP_WORK task = job->timer ? CreateThreadpoolWork(ActivationJob::Run, job.get(), nullptr) : nullptr;
    if (!task) {
        if (job->timer)
            CloseThreadpoolTimer(job->timer);
        activationBusy.clear();
        return ToastActivationRequest::Unavailable;
    }
    job->deadline = GetTickCount64() + timeoutMs;
    // Relative, one-shot timeout. Both callbacks keep using the same job until
    // the work callback has cancelled and drained the timer.
    const auto due = static_cast<ULONGLONG>(-LONGLONG(timeoutMs) * 10000);
    FILETIME time{DWORD(due), DWORD(due >> 32)};
    SetThreadpoolTimer(job->timer, &time, 0, 0);
    [[maybe_unused]] auto* ownedByWorker = job.release();
    SubmitThreadpoolWork(task);
    return ToastActivationRequest::Started;
}

} // namespace atrium
