// Bounded Windows notification worker sessions and host message delivery.
#pragma once

#include "notice.h"

#include <windows.h>

#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace atrium {

// The host message is only a wakeup; the session owns the payloads. Destroying
// the listener drops queued notices and prevents a retired session posting again.
class NotificationInbox {
public:
    NotificationInbox(HWND host, UINT message) : host_(host), message_(message) {}
    NotificationInbox(const NotificationInbox&) = delete;
    NotificationInbox& operator=(const NotificationInbox&) = delete;
    ~NotificationInbox()
    {
        if (stop_)
            CloseHandle(stop_);
    }

    HANDLE StopEvent() const { return stop_; }
    bool Stopped() const { return WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0; }

    bool Post(Notice n)
    {
        std::lock_guard lock(mutex_);
        if (!host_ || (pending_.empty() && !PostMessageW(host_, message_, 0, 0)))
            return false;
        pending_.push_back(std::move(n));
        return true;
    }

    std::vector<Notice> Take()
    {
        std::lock_guard lock(mutex_);
        return std::exchange(pending_, {});
    }

    bool Signal(UINT message, WPARAM w = 0, LPARAM l = 0)
    {
        std::lock_guard lock(mutex_);
        return host_ && PostMessageW(host_, message, w, l);
    }

    void Stop()
    {
        std::lock_guard lock(mutex_);
        host_ = nullptr;
        pending_.clear();
        if (stop_)
            SetEvent(stop_);
    }

private:
    HWND host_;
    UINT message_;
    std::mutex mutex_;
    std::vector<Notice> pending_;
    HANDLE stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
};

// Limit WinRT/SQLite/WPN work to one outstanding session. The retired session
// can remain blocked after UI stop, so the slot must outlive both UI and worker.
inline HANDLE NotificationWorkerSlot()
{
    static HANDLE const slot = CreateSemaphoreW(nullptr, 1, 1, nullptr);
    return slot;
}

template<class State, class Work> bool StartNotificationWorker(std::shared_ptr<State> state, Work work)
{
    const HANDLE slot = NotificationWorkerSlot();
    if (!slot || !state->StopEvent())
        return false;
    struct Job {
        std::shared_ptr<State> state;
        Work work;
        HANDLE slot;
    };
    auto job = std::make_unique<Job>(Job{std::move(state), std::move(work), slot});
    auto callback = [](PTP_CALLBACK_INSTANCE instance, void* data) {
        const std::unique_ptr<Job> running(static_cast<Job*>(data));
        CallbackMayRunLong(instance);
        HANDLE events[] = {running->state->StopEvent(), running->slot};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1)
            return;
        running->work(*running->state);
        ReleaseSemaphore(running->slot, 1, nullptr);
    };
    if (!TrySubmitThreadpoolCallback(callback, job.get(), nullptr))
        return false;
    [[maybe_unused]] auto* ownedByWorker = job.release();
    return true;
}

// The callback owns no resources after the wait returns. In particular, we do
// not call into the provider to cancel an operation that already missed its deadline.
class WpnReadCompletion {
public:
    WpnReadCompletion() : event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~WpnReadCompletion()
    {
        if (event_)
            CloseHandle(event_);
    }
    WpnReadCompletion(const WpnReadCompletion&) = delete;
    WpnReadCompletion& operator=(const WpnReadCompletion&) = delete;
    bool Valid() const { return event_ != nullptr; }
    void Signal() const { SetEvent(event_); }
    DWORD Wait(HANDLE stop, DWORD timeoutMs) const
    {
        HANDLE events[] = {stop, event_};
        return WaitForMultipleObjects(2, events, FALSE, timeoutMs); // stop wins ties
    }

private:
    HANDLE event_;
};

} // namespace atrium
