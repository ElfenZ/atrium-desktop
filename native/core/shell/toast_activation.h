// Original Windows toast actions. Only the identity crosses the UI/worker boundary.
#pragma once

#include "notice.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace atrium {

class NotificationInbox;
using ToastCanContinue = std::function<bool()>;
using ToastActivationWork = std::function<ToastActivationResult(const ToastCanContinue&)>;

struct ToastClick {
    uint64_t cardId;
    uint32_t externalId;
    int64_t created;
    std::wstring appId;
};

bool SupportsToastActivation(std::wstring_view appId);
std::wstring ReadWpnToastXml(const std::wstring& dbPath, const ToastClick& click);
std::wstring ToastLaunchArgument(std::wstring_view appId, std::wstring_view xml);
ToastActivationResult ActivateToast(const std::wstring& dbPath, const ToastClick& click, const ToastCanContinue& canContinue);

// One process-wide action at a time, with no queue and no dependency on the WPN reader slot.
ToastActivationRequest StartToastActivation(std::shared_ptr<NotificationInbox> session, UINT message, uint64_t cardId, ToastActivationWork work,
                                            DWORD timeoutMs = 3000);

} // namespace atrium
