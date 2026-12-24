// A notification as every source delivers it and the cards show it.
#pragma once

#include "icon_image.h"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace atrium {

enum class ToastActivationRequest { Unavailable, Busy, Started };
// Do not try another route when Windows may already have accepted the action.
enum class ToastActivationResult { Rejected, Activated, Indeterminate };

struct NoticeCoveragePart {
    uint32_t externalId = 0;
    int64_t toastCreated = 0;
    uint64_t badgeCredit = 0;
    uint64_t wechatBadgeCredit = 0;
    std::wstring title, body, action; // Windows member content for partial source withdrawal
};

struct Notice {
    uint64_t id = 0;
    std::wstring source;     // "test", "atrium", "windows"
    std::wstring app;        // sender's display name
    std::wstring appId;      // sender's AUMID, used to activate it
    std::wstring title, body;
    std::wstring action;     // "uri:<target>", "app:<aumid>" or empty
    uint32_t externalId = 0; // the listener's id (de-duplication)
    std::vector<uint32_t> externalIds; // all merged listener ids (kept until all are withdrawn)
    ULONGLONG time = 0;      // GetTickCount64 of the latest update
    int count = 1;           // merged notices
    bool unread = true;
    bool countUnread = true; // false for transient status/error toasts that should not bump the bell badge
    bool popupSuppressed = false;
    DWORD pid = 0;                 // sender process id when known (multi-instance isolation)
    std::wstring trayHostKey;      // hosted tray icon key when originated from a tray flash
    IconImage icon;                // resolved app logo for the notification card (empty = text-only)
    int64_t toastCreated = 0; // Windows creation time for an individually actionable toast, never its private launch arguments
    bool activationPending = false;
    std::vector<uint64_t> badgeCredits; // per-toast credits; carried through notification merges
    bool flashFallback = false;    // textless IM placeholder, eligible for replacement by its dedicated reader
    std::wstring conversationKey;  // source-provided identity, never a title guessed by the UI
    std::wstring conversationName; // source-provided display name, independent of the card title
    uint64_t wechatInstance = 0;   // fresh for each process/reader identity
    int wechatUnreadDelta = 0;     // measured increase, not an estimate based on a flash or preview change
    uint64_t wechatBadgeCredit = 0;
    int64_t sourceCreated = 0;     // Windows creation time even when its action cannot be replayed
    std::vector<NoticeCoveragePart> coverage; // includes members that have no badge proof
};

inline bool IsWindowsToast(const Notice& n) { return n.source == L"windows"; }

} // namespace atrium
