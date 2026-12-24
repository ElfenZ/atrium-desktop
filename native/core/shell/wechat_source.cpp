#include "shell/wechat_source.h"
#include "shell/wechat_db.h"

#include "localization.h"

#include "log.h"
#include "shell/uia_client.h"
#include "../posted.h"
#include "win32_path.h"

#include <tlhelp32.h>
#include <uiautomation.h>

#include <winrt/base.h>

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace atrium {

namespace {

struct HeldRow {
    winrt::com_ptr<IUIAutomationElement> element;
    int failures = 0;
};

std::wstring Trim(std::wstring s)
{
    while (!s.empty() && iswspace(s.back()))
        s.pop_back();
    size_t a = s.find_first_not_of(L" \t");
    return a == std::wstring::npos ? std::wstring() : s.substr(a);
}

bool IsDigits(const std::wstring& s)
{
    return !s.empty() && std::ranges::all_of(s, [](wchar_t c) { return iswdigit(c) != 0; });
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suffix)
{
    const size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

// A line that marks a muted chat: 消息免打扰 (or a variant) as a word of its own, as WeChat may put it beside
// the time; the English marks only as the whole line. Never a substring: a summary may well say 免打扰.
bool IsMutedText(const std::wstring& line)
{
    constexpr std::wstring_view kWords[] = {L"消息免打扰", L"免打扰", L"訊息免打擾", L"免打擾"};
    constexpr const wchar_t* kLines[] = {L"Mute Notifications", L"Notifications Muted", L"Muted"};
    const std::wstring t = Trim(line);
    if (std::ranges::any_of(kLines, [&](const wchar_t* m) { return _wcsicmp(t.c_str(), m) == 0; }))
        return true;
    for (size_t from = 0; from < t.size();) {
        const size_t end = std::min(t.find(L' ', from), t.size());
        const std::wstring_view word(t.data() + from, end - from);
        if (std::ranges::find(kWords, word) != std::end(kWords))
            return true;
        from = end + 1;
    }
    return false;
}

// UIA's ItemStatus is the cell's own state, not message text: the marker anywhere in it.
bool ContainsMuteStatus(const std::wstring& status)
{
    return status.find(L"\u514d\u6253\u6270") != std::wstring::npos || status.find(L"\u514d\u6253\u64fe") != std::wstring::npos ||
           FoldCase(status).find(L"mute") != std::wstring::npos;
}

bool IsPinLine(const std::wstring& line) { return line == L"已置顶" || _wcsicmp(line.c_str(), L"Pinned") == 0; }

int ParseUnreadTag(std::wstring tag)
{
    tag = Trim(std::move(tag));
    constexpr const wchar_t* kSuffixes[] = {L"条", L" unread", L" messages", L" message"};
    std::wstring num;
    for (const wchar_t* suffix : kSuffixes) {
        if (EndsWithNoCase(tag, suffix)) {
            num = Trim(tag.substr(0, tag.size() - wcslen(suffix)));
            break;
        }
    }
    if (num.empty())
        return 0;
    if (num.back() == L'+')
        num.pop_back();
    if (!IsDigits(num))
        return 0;
    return _wtoi(num.c_str());
}

bool ParseUnreadPrefix(const std::wstring& line, int& unread, std::wstring& rest)
{
    if (line.size() < 4 || line[0] != L'[')
        return false;
    const size_t close = line.find(L']');
    if (close == std::wstring::npos || close <= 1)
        return false;
    const int count = ParseUnreadTag(line.substr(1, close - 1));
    if (count > 0) {
        unread = count;
        rest = Trim(line.substr(close + 1));
        return true;
    }
    // Badge prefixes like [有人@我] can precede [N条] on the same line.
    const std::wstring tail = Trim(line.substr(close + 1));
    if (tail.size() >= 4 && tail[0] == L'[')
        return ParseUnreadPrefix(tail, unread, rest);
    return false;
}

bool IsAmPmTime(const std::wstring& t)
{
    if (t.size() < 4 || (!EndsWithNoCase(t, L"AM") && !EndsWithNoCase(t, L"PM")))
        return false;
    const std::wstring head = Trim(t.substr(0, t.size() - 2));
    return head.find(L':') != std::wstring::npos && std::ranges::all_of(head, [](wchar_t c) { return iswdigit(c) || c == L':'; });
}

bool IsCjkDate(const std::wstring& t)
{
    if (!t.ends_with(L"日") || t.find(L'月') == std::wstring::npos)
        return false;
    bool hasDigit = false;
    for (wchar_t c : t) {
        if (iswdigit(c))
            hasDigit = true;
        else if (c != L'年' && c != L'月' && c != L'日')
            return false;
    }
    return hasDigit;
}

DWORD WindowPid(HWND h)
{
    if (!h)
        return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid;
}

bool IsWeChatPid(const std::vector<std::pair<DWORD, std::wstring>>& procs, DWORD pid)
{
    return pid != 0 && std::ranges::any_of(procs, [pid](const auto& p) { return p.first == pid; });
}

WeChatBusyState QueryWeChatBusyState(const std::vector<std::pair<DWORD, std::wstring>>& procs)
{
    struct Ctx {
        const std::vector<std::pair<DWORD, std::wstring>>& procs;
        bool dialog = false, hasShownEnabledMain = false;
    } ctx{procs};
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(l);
            if (!IsWindowVisible(h))
                return TRUE;
            const bool ownPid = IsWeChatPid(c->procs, WindowPid(h));
            HWND owner = GetWindow(h, GW_OWNER);
            wchar_t cls[96]{};
            GetClassNameW(h, cls, 96);
            if (owner && (ownPid || IsWeChatPid(c->procs, WindowPid(owner)))) {
                if (wcscmp(cls, L"#32770") == 0 || !IsWindowEnabled(owner) || (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_DLGMODALFRAME) != 0)
                    return c->dialog = true, FALSE;
            } else if (ownPid && wcsstr(cls, L"QWindowIcon")) {
                if (!IsWindowEnabled(h))
                    return c->dialog = true, FALSE;
                c->hasShownEnabledMain = true;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    if (ctx.dialog)
        return WeChatBusyState::Dialog;
    if (HWND fg = GetForegroundWindow(); fg && (IsWeChatPid(procs, WindowPid(fg)) || IsWeChatPid(procs, WindowPid(GetWindow(fg, GW_OWNER))) ||
                                                IsWeChatPid(procs, WindowPid(GetAncestor(fg, GA_ROOTOWNER)))))
        return ctx.hasShownEnabledMain ? WeChatBusyState::ForegroundShown : WeChatBusyState::Foreground;
    return WeChatBusyState::None;
}

WeChatBusyState QueryWeChatBusyStateForPid(DWORD pid)
{
    if (!pid)
        return WeChatBusyState::None;
    return QueryWeChatBusyState({{pid, {}}});
}

bool ShouldReadWeChatWindow(HWND h, DWORD pid, bool* hung = nullptr)
{
    if (WindowPid(h) != pid || GetWindow(h, GW_OWNER) != nullptr)
        return false;
    if ((GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0 || !IsWindowEnabled(h))
        return false;
    wchar_t cls[96]{};
    GetClassNameW(h, cls, 96);
    if (!wcsstr(cls, L"QWindowIcon"))
        return false;
    if (IsHungAppWindow(h)) {
        if (hung)
            *hung = true;
        return false;
    }
    return true;
}

// WeChat's top-level Qt main windows (shown, minimised, or hidden in the tray).
std::vector<HWND> WeChatWindows(DWORD pid, bool& anyHung)
{
    struct Ctx {
        DWORD pid;
        bool& anyHung;
        std::vector<HWND> out;
    } ctx{pid, anyHung, {}};
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(l);
            if (ShouldReadWeChatWindow(h, c->pid, &c->anyHung))
                c->out.push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.out;
}

void DiscoverWeChatProcesses(std::vector<std::pair<DWORD, std::wstring>>& procs)
{
    procs.clear();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (_wcsicmp(pe.szExeFile, L"Weixin.exe") == 0 || _wcsicmp(pe.szExeFile, L"WeChat.exe") == 0)
            procs.emplace_back(pe.th32ProcessID, ProcessImagePath(pe.th32ProcessID));
    if (snap != INVALID_HANDLE_VALUE)
        CloseHandle(snap);
}

enum OpenLogBit : uint32_t {
    LogInvoke = 1u << 0,
    LogSelect = 1u << 1,
    LogLegacy = 1u << 2,
    LogDialog = 1u << 3,
    LogHung = 1u << 4,
    LogTimeout = 1u << 5,
    LogNotFound = 1u << 6,
    LogNoPattern = 1u << 7,
    LogAmbiguous = 1u << 8,
    LogInstanceChanged = 1u << 9,
    LogRejected = 1u << 10,
};

constexpr DWORD kOpenWaitMs = 1500;

void LogOpenOnce(uint32_t& mask, OpenLogBit bit, const wchar_t* message)
{
    if ((mask & bit) == 0) {
        mask |= bit;
        Log(L"%s", message);
    }
}

bool IsVisibleNonIconic(HWND h) { return h && IsWindowVisible(h) && !IsIconic(h); }

bool IsWeChatMainForeground(DWORD pid, HWND lastMainHwnd)
{
    HWND fg = GetForegroundWindow();
    HWND root = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    if (!root || WindowPid(root) != pid || !IsVisibleNonIconic(root))
        return false;
    if (lastMainHwnd && IsWindow(lastMainHwnd))
        return root == lastMainHwnd;
    if (GetWindow(root, GW_OWNER) != nullptr || (GetWindowLongPtrW(root, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0 || !IsWindowEnabled(root))
        return false;
    wchar_t cls[96]{};
    GetClassNameW(root, cls, int(std::size(cls)));
    if (wcscmp(cls, L"WeChatMainWndForPC") == 0)
        return true;
    if (!wcsstr(cls, L"QWindowIcon"))
        return false;
    wchar_t title[64]{};
    InternalGetWindowText(root, title, int(std::size(title)));
    return title[0] == L'\0' || wcscmp(title, L"微信") == 0 || _wcsicmp(title, L"WeChat") == 0;
}

std::vector<HWND> VisibleWeChatWindows(const std::map<DWORD, HWND>& lastMainByPid, DWORD targetPid, bool& anyHung)
{
    std::vector<HWND> out;
    auto append = [&](HWND h) {
        if (IsVisibleNonIconic(h) && std::ranges::find(out, h) == out.end())
            out.push_back(h);
    };
    if (auto it = lastMainByPid.find(targetPid); it != lastMainByPid.end() && ShouldReadWeChatWindow(it->second, targetPid, &anyHung))
        append(it->second);
    for (HWND h : WeChatWindows(targetPid, anyHung))
        append(h);
    return out;
}

template<class CanDispatch> bool ActivateChatCell(IUIAutomationElement* e, uint32_t& loggedMask, CanDispatch canDispatch)
{
    // Once a pattern actually receives the action, do not try another pattern on failure:
    // the provider might already have handled it. A successful call is only a dispatch.
    const auto dispatch = [&](auto action, OpenLogBit method, const wchar_t* message) {
        if (!canDispatch())
            return false;
        if (SUCCEEDED(action())) {
            LogOpenOnce(loggedMask, method, message);
            return true;
        }
        LogOpenOnce(loggedMask, LogRejected, L"wechat: chat action did not complete");
        return false;
    };
    winrt::com_ptr<IUIAutomationInvokePattern> invoke;
    if (SUCCEEDED(e->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(invoke.put()))) && invoke)
        return dispatch([&] { return invoke->Invoke(); }, LogInvoke, L"wechat: requested chat via InvokePattern");
    winrt::com_ptr<IUIAutomationSelectionItemPattern> select;
    if (SUCCEEDED(e->GetCurrentPatternAs(UIA_SelectionItemPatternId, IID_PPV_ARGS(select.put()))) && select)
        return dispatch([&] { return select->Select(); }, LogSelect, L"wechat: requested chat via SelectionItemPattern");
    winrt::com_ptr<IUIAutomationLegacyIAccessiblePattern> legacy;
    if (SUCCEEDED(e->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, IID_PPV_ARGS(legacy.put()))) && legacy)
        return dispatch([&] { return legacy->DoDefaultAction(); }, LogLegacy, L"wechat: requested chat via LegacyIAccessible");
    LogOpenOnce(loggedMask, LogNoPattern, L"wechat: open chat failed (no supported UIA pattern)");
    return false;
}

enum class OpenSearch { NotReady, Scanned, Ambiguous };
enum class OpenCellIdentity { Unavailable, Different, Matches };

OpenCellIdentity ReadOpenCellIdentity(IUIAutomationElement* element, const std::wstring& chat, const std::wstring& key)
{
    BSTR name = nullptr, id = nullptr;
    const bool read = SUCCEEDED(element->get_CurrentAutomationId(&id)) && SUCCEEDED(element->get_CurrentName(&name));
    const bool matched = read && id && name && MatchesWeChatOpenCell(name, id, chat, key);
    SysFreeString(name);
    SysFreeString(id);
    return !read ? OpenCellIdentity::Unavailable : matched ? OpenCellIdentity::Matches : OpenCellIdentity::Different;
}

OpenSearch FindOpenChatCell(IUIAutomation* uia, IUIAutomationCondition* cells, HWND target, const std::wstring& chat, const std::wstring& key,
                            ULONGLONG deadline, winrt::com_ptr<IUIAutomationElement>& match, HWND& matchedWindow)
{
    winrt::com_ptr<IUIAutomationElement> root;
    winrt::com_ptr<IUIAutomationElementArray> all;
    if (GetTickCount64() >= deadline || FAILED(uia->ElementFromHandle(target, root.put())) || !root ||
        FAILED(root->FindAll(TreeScope_Descendants, cells, all.put())) || !all)
        return OpenSearch::NotReady;
    int n = 0;
    if (FAILED(all->get_Length(&n)) || n == 0)
        return OpenSearch::NotReady;
    for (int i = 0; i < n; ++i) {
        winrt::com_ptr<IUIAutomationElement> e;
        if (GetTickCount64() >= deadline || FAILED(all->GetElement(i, e.put())) || !e)
            return OpenSearch::NotReady;
        const auto identity = ReadOpenCellIdentity(e.get(), chat, key);
        if (identity == OpenCellIdentity::Unavailable)
            return OpenSearch::NotReady;
        if (identity != OpenCellIdentity::Matches)
            continue;
        if (match)
            return OpenSearch::Ambiguous;
        match = std::move(e);
        matchedWindow = target;
    }
    return OpenSearch::Scanned;
}

} // namespace

bool IsGenericWeChatAutomationId(std::wstring_view id)
{
    if (id.empty())
        return true;
    constexpr const wchar_t* kGeneric[] = {L"session_item", L"chat_item", L"item", L"chatsessioncell", L"mmui::chatsessioncell", L"session_cell"};
    return std::ranges::any_of(
        kGeneric, [&](const wchar_t* g) { return std::ranges::equal(id, std::wstring_view(g), [](wchar_t a, wchar_t b) { return towlower(a) == b; }); });
}

void NormalizeWeChatRows(std::vector<std::pair<std::wstring, WeChatRow>>& rows, std::set<std::wstring>* persistentCollisions)
{
    // If multiple distinct chats share the same AutomationId (e.g. WeChat 4.x Qt rows), fall back to
    // chat name as key; then deduplicate repeated cells with the same key so one cannot reset another.
    std::map<std::wstring, std::wstring> firstChatByKey;
    std::set<std::wstring> collidingKeys;
    for (const auto& [rawKey, r] : rows) {
        if (rawKey.empty() || IsGenericWeChatAutomationId(rawKey))
            continue;
        auto [it, inserted] = firstChatByKey.emplace(rawKey, r.chat);
        if (!inserted && it->second != r.chat) {
            collidingKeys.insert(rawKey);
            if (persistentCollisions && persistentCollisions->size() < 256)
                persistentCollisions->insert(rawKey);
        }
    }
    std::vector<std::pair<std::wstring, WeChatRow>> out;
    out.reserve(rows.size());
    std::map<std::wstring, size_t> indexByKey;
    for (auto& [rawKey, r] : rows) {
        const bool knownCollision = collidingKeys.contains(rawKey) || (persistentCollisions && persistentCollisions->contains(rawKey));
        r.trustedKey = r.trustedKey && !IsGenericWeChatAutomationId(rawKey) && !knownCollision;
        std::wstring key = r.trustedKey ? rawKey : r.chat;
        if (key.empty())
            continue;
        if (const auto it = indexByKey.find(key); it != indexByKey.end()) {
            WeChatRow& prev = out[it->second].second;
            prev.unread = std::max(prev.unread, r.unread);
            if (prev.summary.empty())
                prev.summary = r.summary;
            prev.muted = prev.muted || r.muted;
            prev.collapsed = prev.collapsed || r.collapsed;
            prev.official = prev.official || r.official;
            prev.selfSent = prev.selfSent && r.selfSent;
            prev.trustedKey = false;
            continue;
        }
        indexByKey[key] = out.size();
        out.emplace_back(std::move(key), std::move(r));
    }
    rows = std::move(out);
}

bool HasWeChatUnreadIncrease(const std::vector<std::pair<std::wstring, WeChatRow>>& rows, bool blockOfficial,
                             const std::map<std::wstring, WeChatChatState>& states)
{
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& [key, r] = rows[i];
        const bool suppressed = r.muted || r.collapsed || (blockOfficial && r.official);
        if (suppressed || r.selfSent)
            continue;
        const auto old = states.find(key);
        const bool seenBefore = old != states.end();
        const int oldUnread = seenBefore ? old->second.unread : 0;
        // A chat not seen before counts only at the top of the list, where a new message puts it.
        const bool countRose = seenBefore ? r.unread > oldUnread : (r.unread > 0 && i < 3);
        const bool summaryChanged = seenBefore && !r.summary.empty() && r.summary != old->second.summary;
        if (countRose || (summaryChanged && r.unread >= 99 && oldUnread >= 99))
            return true;
    }
    return false;
}

std::vector<Notice> DiffWeChatRows(const std::vector<std::pair<std::wstring, WeChatRow>>& rows, bool baseline, bool blockOfficial,
                                   std::map<std::wstring, WeChatChatState>& states, bool allowOpenSummary)
{
    std::vector<Notice> events;
    const bool anyUnreadIncrease = HasWeChatUnreadIncrease(rows, blockOfficial, states);
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& [key, r] = rows[i];
        auto old = states.find(key);
        const bool seenBefore = old != states.end();
        const int oldUnread = seenBefore ? old->second.unread : 0;
        const bool suppressed = r.muted || r.collapsed || (blockOfficial && r.official);
        // A chat not seen before counts only at the top of the list,
        // where a new message puts it (scrolling brings old ones in).
        const bool countRose = seenBefore ? r.unread > oldUnread : (r.unread > 0 && i < 3);
        const bool summaryChanged = seenBefore && !r.summary.empty() && r.summary != old->second.summary;
        const bool saturatedRose = summaryChanged && r.unread >= 99 && oldUnread >= 99;
        // An open chat in an unfocused WeChat window keeps unread == 0 while its preview updates. Only
        // when WeChat flashes without another unread increase (phone-sent replies in open chats have no
        // flash of their own: #293, #306).
        const bool openSummaryRose = allowOpenSummary && !anyUnreadIncrease && summaryChanged && oldUnread == 0 && r.unread == 0;
        const bool rose = baseline && !suppressed && !r.selfSent && (countRose || saturatedRose || openSummaryRose);
        // Not gated on baseline: WeChat in front clears it, and reading happens there (#79).
        const bool trustedKey = r.trustedKey && !key.empty();
        const bool sameConversation = seenBefore && trustedKey && old->second.trustedKey && (old->second.chat.empty() || old->second.chat == r.chat);
        const bool read = sameConversation && oldUnread > 0 && r.unread == 0;
        if (rose || read) {
            Notice ev;
            ev.source = L"wechat";
            ev.title = r.chat;
            ev.body = r.summary;
            ev.unread = rose;
            if (trustedKey)
                ev.conversationKey = key;
            if (!r.collapsed)
                ev.conversationName = r.chat;
            if (rose && sameConversation && countRose)
                ev.wechatUnreadDelta = r.unread - oldUnread;
            events.push_back(std::move(ev));
        }
        states[key] = WeChatChatState{r.unread, r.summary, r.chat, trustedKey};
    }
    if (states.size() > 512) {
        std::erase_if(states, [&](const auto& kv) { return std::ranges::none_of(rows, [&](const auto& row) { return row.first == kv.first; }); });
        while (states.size() > 512)
            states.erase(states.begin());
    }
    return events;
}

int SumWeChatUnread(const std::vector<std::pair<std::wstring, WeChatRow>>& rows, bool blockOfficial)
{
    int total = 0;
    for (const auto& [key, r] : rows) {
        if (!r.muted && !r.collapsed && !(blockOfficial && r.official) && r.unread > 0)
            total += r.unread;
    }
    return total;
}

void AcknowledgeWeChatUnread(const std::map<std::wstring, WeChatChatState>& states, std::map<std::wstring, int>& ackedUnread)
{
    for (const auto& [key, st] : states) {
        if (st.unread > 0)
            ackedUnread[key] = st.unread;
        else
            ackedUnread.erase(key);
    }
}

int ComputeWeChatBadgeUnread(const std::vector<std::pair<std::wstring, WeChatRow>>& rows, bool blockOfficial, bool acknowledgeAll,
                             std::map<std::wstring, int>& ackedUnread)
{
    int total = 0;
    for (const auto& [key, r] : rows) {
        const bool suppressed = r.muted || r.collapsed || (blockOfficial && r.official);
        if (suppressed || r.unread <= 0) {
            ackedUnread.erase(key);
            continue;
        }
        if (acknowledgeAll) {
            ackedUnread[key] = r.unread;
            continue;
        }
        const auto it = ackedUnread.find(key);
        if (it != ackedUnread.end()) {
            if (r.unread < it->second)
                it->second = r.unread;
            else
                total += r.unread - it->second;
        } else {
            total += r.unread;
        }
    }
    if (ackedUnread.size() > 512) {
        std::erase_if(ackedUnread, [&](const auto& kv) { return std::ranges::none_of(rows, [&](const auto& row) { return row.first == kv.first; }); });
        while (ackedUnread.size() > 512)
            ackedUnread.erase(ackedUnread.begin());
    }
    return acknowledgeAll ? 0 : total;
}

namespace {

std::atomic_uint64_t nextWeChatEvidence{0};

uint64_t WeChatProcessCreation(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    const BOOL known = GetProcessTimes(process, &created, &exited, &kernel, &user);
    CloseHandle(process);
    return known ? (uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime : 0;
}

void ReadRow(IUIAutomationElement* e, std::vector<std::pair<std::wstring, WeChatRow>>& rows)
{
    if (!e)
        return;
    BSTR id = nullptr, name = nullptr;
    if (SUCCEEDED(e->get_CachedAutomationId(&id)) && SUCCEEDED(e->get_CachedName(&name)) && name) {
        std::wstring fallback;
        VARIANT val{};
        if (SUCCEEDED(e->GetCachedPropertyValue(UIA_ValueValuePropertyId, &val))) {
            if (val.vt == VT_BSTR && val.bstrVal && *val.bstrVal)
                fallback = val.bstrVal;
            VariantClear(&val);
        }
        if (fallback.empty()) {
            BSTR help = nullptr;
            if (SUCCEEDED(e->get_CachedHelpText(&help)) && help && *help)
                fallback = help;
            SysFreeString(help);
        }
        std::wstring itemStatus;
        BSTR status = nullptr;
        if (SUCCEEDED(e->get_CachedItemStatus(&status)) && status && *status)
            itemStatus = status;
        SysFreeString(status);
        WeChatRow r = ParseWeChatRow(name, fallback, itemStatus);
        r.trustedKey = id && *id && !IsGenericWeChatAutomationId(id);
        std::wstring key = r.trustedKey ? id : r.chat;
        if (!r.chat.empty())
            rows.emplace_back(std::move(key), std::move(r));
    }
    SysFreeString(id);
    SysFreeString(name);
}

bool ReadLiveWindow(IUIAutomation* uia, IUIAutomationCondition* cells, IUIAutomationCacheRequest* cache, HWND h,
                    std::vector<std::pair<std::wstring, WeChatRow>>& rows, std::vector<HeldRow>& held, HWND& lastMainHwnd)
{
    winrt::com_ptr<IUIAutomationElement> root;
    winrt::com_ptr<IUIAutomationElementArray> all;
    if (FAILED(uia->ElementFromHandle(h, root.put())) || !root || FAILED(root->FindAllBuildCache(TreeScope_Descendants, cells, cache, all.put())) || !all)
        return false;
    int n = 0;
    all->get_Length(&n);
    std::vector<HeldRow> elements;
    for (int i = 0; i < n; ++i) {
        winrt::com_ptr<IUIAutomationElement> e;
        all->GetElement(i, e.put());
        ReadRow(e.get(), rows);
        if (e)
            elements.push_back({std::move(e), 0});
    }
    if (n == 0)
        return false;
    held = std::move(elements);
    lastMainHwnd = h;
    return true;
}

bool ReadLiveWindowsForPid(IUIAutomation* uia, IUIAutomationCondition* cells, IUIAutomationCacheRequest* cache, DWORD pid,
                           std::vector<std::pair<std::wstring, WeChatRow>>& rows, std::vector<HeldRow>& held, HWND& lastMainHwnd, bool& anyHung)
{
    if (lastMainHwnd && WindowPid(lastMainHwnd) == pid && ShouldReadWeChatWindow(lastMainHwnd, pid, &anyHung) &&
        ReadLiveWindow(uia, cells, cache, lastMainHwnd, rows, held, lastMainHwnd))
        return true;
    for (HWND h : WeChatWindows(pid, anyHung))
        if (h != lastMainHwnd && ReadLiveWindow(uia, cells, cache, h, rows, held, lastMainHwnd))
            return true;
    return false;
}

bool ReadHeldRows(IUIAutomationCacheRequest* cache, std::vector<HeldRow>& held, std::vector<std::pair<std::wstring, WeChatRow>>& rows)
{
    for (size_t i = 0; i < held.size();) {
        winrt::com_ptr<IUIAutomationElement> fresh;
        const HRESULT hr = held[i].element->BuildUpdatedCache(cache, fresh.put());
        if (SUCCEEDED(hr) && fresh) {
            held[i++].failures = 0;
            ReadRow(fresh.get(), rows);
        } else if (hr == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE) || ++held[i].failures >= 3) {
            held.erase(held.begin() + ptrdiff_t(i)); // gone (WeChat restarted, the list rebuilt)
        } else {
            ++i;
        }
    }
    return !rows.empty();
}

} // namespace

bool IsWeChatTime(const std::wstring& s)
{
    const std::wstring t = Trim(s);
    if (t.empty() || t.size() > 24)
        return false;
    if (t == L"刚刚" || t == L"昨天" || t == L"前天" || t.starts_with(L"星期") || _wcsicmp(t.c_str(), L"Yesterday") == 0)
        return true;
    if (t.ends_with(L"分钟前") && t.size() > 3 && IsDigits(t.substr(0, t.size() - 3)))
        return true;
    if (t.ends_with(L"小时前") && t.size() > 3 && IsDigits(t.substr(0, t.size() - 3)))
        return true;
    if (IsAmPmTime(t) || IsCjkDate(t))
        return true;
    return std::ranges::any_of(t, [](wchar_t c) { return iswdigit(c) != 0; }) &&
           std::ranges::any_of(t, [](wchar_t c) { return c == L':' || c == L'/' || c == L'-'; }) &&
           std::ranges::all_of(t, [](wchar_t c) { return iswdigit(c) || c == L':' || c == L'/' || c == L'-'; });
}

bool IsCollapsedWeChatRow(const std::wstring& chat)
{
    const std::wstring t = Trim(chat);
    return t == L"折叠的群聊" || t == L"折叠置顶聊天" || t == L"折叠的聊天" || _wcsicmp(t.c_str(), L"Collapsed Chats") == 0 ||
           _wcsicmp(t.c_str(), L"Folded Group Chats") == 0;
}

bool IsOfficialWeChatRow(const std::wstring& chat)
{
    const std::wstring t = Trim(chat);
    constexpr const wchar_t* kNames[] = {
        L"公众号", L"订阅号", L"订阅号消息", L"服务号", L"服务号消息", L"Official Accounts", L"Subscriptions", L"Subscription Accounts", L"Service Accounts"};
    return std::ranges::any_of(kNames, [&](const wchar_t* n) { return _wcsicmp(t.c_str(), n) == 0; });
}

// A row's name, line by line: the chat; optional tag/pin lines; "[N条] summary" or
// "[N条]" and the summary on the following line, or only the summary when read; the time;
// and "消息免打扰" for a muted chat.
WeChatRow ParseWeChatRow(const std::wstring& name, const std::wstring& fallbackText, const std::wstring& itemStatus)
{
    std::vector<std::wstring> lines;
    size_t from = 0;
    for (;;) {
        const size_t nl = name.find(L'\n', from);
        lines.push_back(Trim(name.substr(from, nl == std::wstring::npos ? std::wstring::npos : nl - from)));
        if (nl == std::wstring::npos)
            break;
        from = nl + 1;
    }
    WeChatRow r;
    if (lines.empty())
        return r;
    r.chat = lines[0];
    r.collapsed = IsCollapsedWeChatRow(r.chat);
    r.official = IsOfficialWeChatRow(r.chat);
    r.muted = r.collapsed || IsMutedText(fallbackText) || ContainsMuteStatus(itemStatus);
    bool sawUnread = false;
    bool summaryAfterUnread = false;
    std::wstring preTag;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::wstring& l = lines[i];
        if (l.empty() || IsPinLine(l))
            continue;
        if (IsMutedText(l)) {
            r.muted = true;
            continue;
        }
        int count = 0;
        std::wstring rest;
        if (r.unread == 0 && ParseUnreadPrefix(l, count, rest)) {
            r.unread = count;
            sawUnread = true;
            if (!r.summary.empty() && !summaryAfterUnread) {
                preTag = std::move(r.summary);
                r.summary.clear();
            }
            if (!rest.empty() && !IsWeChatTime(rest)) {
                r.summary = std::move(rest);
                summaryAfterUnread = true;
            }
            continue;
        }
        if (!IsWeChatTime(l)) {
            if (sawUnread && !summaryAfterUnread) {
                r.summary = l;
                summaryAfterUnread = true;
            } else if (r.summary.empty()) {
                r.summary = l;
            }
        }
    }
    if (r.summary.empty()) {
        const std::wstring fb = Trim(fallbackText);
        if (!fb.empty() && fb != r.chat && !IsWeChatTime(fb) && !IsMutedText(fb) && !IsPinLine(fb))
            r.summary = fb;
        else if (!preTag.empty())
            r.summary = std::move(preTag);
    }
    return r;
}

WeChatSource::WeChatSource(HWND notify, UINT msg, UINT badgeMsg)
    : notify_(notify),
      msg_(msg),
      badgeMsg_(badgeMsg),
      wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr))
{
    thread_ = std::thread([this] { Run(); });
}

WeChatSource::~WeChatSource()
{
    stop_ = true;
    SetEvent(wake_);
    thread_.join();
    CloseHandle(wake_);
}

bool ShouldBreakWeChatCooldown(WeChatBusyState prev, WeChatBusyState now)
{
    return (prev == WeChatBusyState::None && now == WeChatBusyState::ForegroundShown) ||
           ((prev == WeChatBusyState::ForegroundShown || prev == WeChatBusyState::Foreground) && now == WeChatBusyState::None);
}

WeChatThrottleOutput EvaluateWeChatThrottle(const WeChatThrottleInput& in)
{
    constexpr ULONGLONG kForegroundUnreadGapMs = 2000;
    constexpr DWORD kBusyWaitMs = 1000;

    WeChatThrottleOutput out{};
    out.nextBusyUntilTick = in.busyUntilTick;
    out.nextSampledWhileBusy = in.sampledWhileBusy;
    out.nextFollowUpTick = in.followUpTick;
    if (in.busy == WeChatBusyState::None)
        out.nextSampledWhileBusy = false;

    if (in.breakCooldown && (in.busy == WeChatBusyState::ForegroundShown || in.busy == WeChatBusyState::None)) {
        if (in.busy == WeChatBusyState::ForegroundShown) {
            out.nextSampledWhileBusy = true;
            out.nextBusyUntilTick = in.tick + 300;
            if (in.hasHeld && in.unread == 0)
                out.waitMs = kBusyWaitMs;
        }
        out.nextFollowUpTick = 0;
        return out;
    }

    const bool initialSample = in.busy == WeChatBusyState::ForegroundShown && !in.hasHeld && !in.sampledWhileBusy;
    const bool foregroundUnreadSample = in.busy == WeChatBusyState::ForegroundShown && in.unread > 0;
    if (initialSample)
        out.nextSampledWhileBusy = true;

    if (foregroundUnreadSample && !initialSample) {
        out.nextBusyUntilTick = in.tick + 300;
        out.nextFollowUpTick = 0;
        if (in.lastRead && in.tick - in.lastRead < kForegroundUnreadGapMs)
            out.waitMs = DWORD(std::min<ULONGLONG>(kBusyWaitMs, kForegroundUnreadGapMs - (in.tick - in.lastRead)));
        return out;
    }

    if ((in.busy != WeChatBusyState::None && !initialSample) || (!initialSample && in.tick < in.busyUntilTick)) {
        if (in.busy != WeChatBusyState::None)
            out.nextBusyUntilTick = in.tick + 300;
        out.nextFollowUpTick = 0;
        out.waitMs = in.busy != WeChatBusyState::None ? kBusyWaitMs : DWORD(std::min<ULONGLONG>(kBusyWaitMs, in.busyUntilTick - in.tick));
        return out;
    }

    const DWORD minGap = (in.flashWake || (in.followUpTick && in.tick >= in.followUpTick)) ? 200 : 1000;
    if (in.followUpTick && in.tick >= in.followUpTick)
        out.nextFollowUpTick = 0;
    if (in.lastRead && in.tick - in.lastRead < minGap) {
        out.waitMs = DWORD(minGap - (in.tick - in.lastRead));
        return out;
    }
    if (in.flashWake)
        out.nextFollowUpTick = in.tick + 450;
    return out;
}

namespace {

// How recent WeChat's flash must be for an open chat's new preview to count as a message (#293): the
// flash comes first, the list shows the message within a read or two.
constexpr ULONGLONG kOpenSummaryFlashMs = 6000;

winrt::com_ptr<IUIAutomation> CreateWeChatUia(const std::atomic<bool>& stop, HANDLE wake, winrt::com_ptr<IUIAutomationCondition>& cells,
                                              winrt::com_ptr<IUIAutomationCacheRequest>& cache)
{
    return CreateUia(stop, wake, L"wechat", [&](IUIAutomation* u) {
        cells = nullptr;
        VARIANT v{};
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(L"mmui::ChatSessionCell");
        HRESULT hr = u->CreatePropertyCondition(UIA_ClassNamePropertyId, v, cells.put());
        VariantClear(&v);
        if (FAILED(hr))
            return hr;
        return CreateRawCache(u, {UIA_AutomationIdPropertyId, UIA_NamePropertyId, UIA_ValueValuePropertyId, UIA_HelpTextPropertyId, UIA_ItemStatusPropertyId},
                              cache, true);
    });
}

} // namespace

struct WeChatSource::WeChatInstance {
    struct BadgeCredit {
        int firstUnread, lastUnread;
        uint64_t id;
    };
    DWORD pid = 0;
    uint64_t processCreated = 0;
    uint64_t identity = 0;
    std::wstring exe;
    HWND lastMainHwnd = nullptr;
    std::vector<HeldRow> held;
    std::map<std::wstring, WeChatChatState> states;
    std::map<std::wstring, int> ackedUnread;
    std::map<std::wstring, std::vector<BadgeCredit>> badgeCredits;
    std::set<std::wstring> collidingRowIds;
    std::unique_ptr<WeChatDbReader> dbReader;
    bool usingDb = false;
    bool baseline = false;
    bool reading = false;
    bool pendingForegroundSync = false;
    bool foregroundAckPending = false;
    int state = -1; // 0 absent, 1 no list, 2 live, 3 held, 4 local database
    int unread = 0;
    ULONGLONG busyUntilTick = 0;
    ULONGLONG lastRead = 0;
    ULONGLONG lastForegroundTick = 0;
    ULONGLONG followUpTick = 0;
    ULONGLONG lastFlashAt = 0;
    ULONGLONG openSummaryFlashTick = 0;
    bool flashWake = false;
    bool sampledWhileBusy = false;
    WeChatBusyState prevBusy = WeChatBusyState::None;
};

struct WeChatSource::LoopState {
    std::map<DWORD, WeChatInstance> instances;
    std::vector<std::pair<DWORD, std::wstring>> procs;
    std::vector<Notice> notices;
    std::map<DWORD, HWND> lastMainByPid;
    IUIAutomationCacheRequest* cache = nullptr;
    ULONGLONG listed = 0;
    ULONGLONG tick = 0;
    uint32_t openLoggedMask = 0;
    bool wasRunning = false;

    void RefreshProcesses(UiaWindowWake& windows, ULONGLONG nowTick)
    {
        const bool hasReadable = std::ranges::any_of(instances, [](const auto& kv) { return kv.second.state >= 2; });
        if (!listed || nowTick - listed >= 10000 || (!hasReadable && nowTick - listed >= 2000)) {
            DiscoverWeChatProcesses(procs);
            listed = nowTick;
            windows.SetProcesses(procs);
        }
        lastMainByPid.clear();
        for (const auto& [pid, inst] : instances)
            if (inst.lastMainHwnd)
                lastMainByPid[pid] = inst.lastMainHwnd;
    }
};

bool MatchesWeChatCellName(const std::wstring& cellName, const std::wstring& chat) { return !chat.empty() && ParseWeChatRow(cellName).chat == chat; }

bool MatchesWeChatOpenCell(const std::wstring& cellName, std::wstring_view cellKey, const std::wstring& chat, std::wstring_view conversationKey)
{
    return !IsGenericWeChatAutomationId(conversationKey) && cellKey == conversationKey && MatchesWeChatCellName(cellName, chat);
}

bool WeChatSource::IsCurrentOpenInstance(DWORD pid, uint64_t instance) const
{
    if (!pid || !instance || stop_)
        return false;
    const uint64_t created = WeChatProcessCreation(pid);
    std::lock_guard lock(readingMu_);
    const auto found = openInstances_.find(pid);
    return found != openInstances_.end() && found->second.Matches(instance, created);
}

void WeChatSource::RequestOpenChat(const std::wstring& chat, DWORD pid, const std::wstring& conversationKey, uint64_t instance)
{
    if (chat.empty() || IsGenericWeChatAutomationId(conversationKey) || !pid || !instance || stop_ || !wake_)
        return;
    {
        std::scoped_lock lock(openMu_);
        pendingOpen_ = {chat, conversationKey, pid, instance, GetTickCount64() + kOpenWaitMs};
    }
    SetEvent(wake_);
}

void WeChatSource::HandlePendingOpen(IUIAutomation* uia, IUIAutomationCondition* cells, LoopState& loop)
{
    PendingOpen request;
    {
        std::scoped_lock lock(openMu_);
        request = std::exchange(pendingOpen_, {});
    }
    if (!request.pid)
        return;
    const auto canDispatch = [&] {
        if (stop_)
            return false;
        if (GetTickCount64() >= request.deadline) {
            LogOpenOnce(loop.openLoggedMask, LogTimeout, L"wechat: open chat timed out");
            return false;
        }
        if (!IsCurrentOpenInstance(request.pid, request.instance)) {
            LogOpenOnce(loop.openLoggedMask, LogInstanceChanged, L"wechat: open chat skipped (instance changed)");
            return false;
        }
        return true;
    };
    while (canDispatch()) {
        if (QueryWeChatBusyStateForPid(request.pid) == WeChatBusyState::Dialog) {
            LogOpenOnce(loop.openLoggedMask, LogDialog, L"wechat: open chat skipped (modal dialog)");
            return;
        }
        bool anyHung = false;
        const auto targets = VisibleWeChatWindows(loop.lastMainByPid, request.pid, anyHung);
        if (anyHung) {
            LogOpenOnce(loop.openLoggedMask, LogHung, L"wechat: open chat skipped (hung window)");
            return;
        }
        winrt::com_ptr<IUIAutomationElement> match;
        HWND matchedWindow = nullptr;
        bool fullyScanned = !targets.empty();
        for (HWND target : targets) {
            const auto result = FindOpenChatCell(uia, cells, target, request.chat, request.key, request.deadline, match, matchedWindow);
            if (result == OpenSearch::Ambiguous) {
                LogOpenOnce(loop.openLoggedMask, LogAmbiguous, L"wechat: open chat skipped (ambiguous conversation)");
                return;
            }
            fullyScanned &= result == OpenSearch::Scanned;
        }
        if (fullyScanned) {
            if (!match) {
                LogOpenOnce(loop.openLoggedMask, LogNotFound, L"wechat: open chat skipped (no verified cell in visible list)");
                return;
            }
            // A virtualized row can be reassigned while obtaining its action pattern.
            const auto stillMatches = [&] {
                if (!canDispatch())
                    return false;
                if (ReadOpenCellIdentity(match.get(), request.chat, request.key) != OpenCellIdentity::Matches || WindowPid(matchedWindow) != request.pid) {
                    LogOpenOnce(loop.openLoggedMask, LogNotFound, L"wechat: open chat skipped (conversation target changed)");
                    return false;
                }
                return canDispatch();
            };
            if (ActivateChatCell(match.get(), loop.openLoggedMask, stillMatches))
                loop.lastMainByPid[request.pid] = matchedWindow;
            return;
        }
        const auto now = GetTickCount64();
        if (now < request.deadline)
            WaitForUiaWake(wake_, DWORD(std::min<ULONGLONG>(150, request.deadline - now)));
    }
}

void WeChatSource::PublishInstanceRows(WeChatInstance& inst, LoopState& loop, WeChatBusyState busy, bool mainForeground,
                                       const std::vector<std::pair<std::wstring, WeChatRow>>& rawRows, int nextState, bool flashWake)
{
    std::vector<std::pair<std::wstring, WeChatRow>> rows = rawRows;
    NormalizeWeChatRows(rows, &inst.collidingRowIds);
    inst.state = nextState;
    inst.reading = true;
    // In ForegroundShown suppress all alerts; on first ForegroundShown -> None read, sync open-chat
    // summary silently while still delivering real unread 0 -> 1 messages arriving right after switching away.
    const bool syncOnly = busy == WeChatBusyState::ForegroundShown;
    const bool hasUnreadIncrease = (!mainForeground && inst.baseline) ? HasWeChatUnreadIncrease(rows, blockOfficial_, inst.states) : false;
    const bool freshFlash =
        inst.openSummaryFlashTick != 0 && loop.tick >= inst.openSummaryFlashTick && loop.tick - inst.openSummaryFlashTick < kOpenSummaryFlashMs;
    const bool allowOpenSummary = !inst.pendingForegroundSync && freshFlash && !hasUnreadIncrease;
    const bool flashSinceForeground = flashWake || inst.lastFlashAt > inst.lastForegroundTick;
    const bool acknowledgeAll = mainForeground || (inst.foregroundAckPending && !flashSinceForeground && !hasUnreadIncrease);
    inst.unread = ComputeWeChatBadgeUnread(rows, blockOfficial_, acknowledgeAll, inst.ackedUnread);
    if (!inst.identity && inst.processCreated)
        inst.identity = ++nextWeChatEvidence;
    std::map<std::wstring, const WeChatRow*> badgeRows;
    for (const auto& [key, row] : rows) {
        if (row.trustedKey && row.unread > 0 && !row.muted && !row.collapsed && !(blockOfficial_ && row.official))
            badgeRows.emplace(key, &row);
    }
    const auto floor = [&](const std::wstring& key) {
        const auto ack = inst.ackedUnread.find(key);
        return ack == inst.ackedUnread.end() ? 0 : ack->second;
    };
    for (auto it = inst.badgeCredits.begin(); it != inst.badgeCredits.end();) {
        const auto& key = it->first;
        const auto current = badgeRows.find(key);
        const auto old = inst.states.find(key);
        // A decrease or a gap in observations does not identify which old
        // messages remain; discard their proof, not their inbox cards.
        if (current != badgeRows.end() && old != inst.states.end() && current->second->chat == old->second.chat &&
            current->second->unread >= old->second.unread)
            std::erase_if(it->second, [&](const auto& credit) { return credit.firstUnread <= floor(key) || credit.lastUnread > current->second->unread; });
        else
            it->second.clear();
        it = it->second.empty() ? inst.badgeCredits.erase(it) : std::next(it);
    }
    bool postedAlert = false;
    for (Notice& n : DiffWeChatRows(rows, inst.baseline && !syncOnly, blockOfficial_, inst.states, allowOpenSummary)) {
        if (!postCards_ || (!n.unread && !inst.identity))
            continue;
        n.pid = inst.pid;
        n.wechatInstance = inst.identity;
        if (n.unread) {
            n.app = Tr(L"WeChat");
            n.appId = inst.exe;
            if (n.body.empty())
                n.body = Tr(L"New message");
            if (!inst.exe.empty())
                n.action = L"app:" + inst.exe;
            const auto measured = badgeRows.find(n.conversationKey);
            if (n.wechatInstance && n.wechatUnreadDelta > 0 && measured != badgeRows.end()) {
                const int unread = measured->second->unread;
                const int firstUnread = unread - n.wechatUnreadDelta + 1;
                if (firstUnread > floor(n.conversationKey)) {
                    n.wechatBadgeCredit = ++nextWeChatEvidence;
                    inst.badgeCredits[n.conversationKey].push_back({firstUnread, unread, n.wechatBadgeCredit});
                }
            }
            postedAlert = true;
        }
        loop.notices.push_back(std::move(n));
    }
    if (postedAlert ||
        (inst.openSummaryFlashTick != 0 && loop.tick >= inst.openSummaryFlashTick && loop.tick - inst.openSummaryFlashTick >= kOpenSummaryFlashMs))
        inst.openSummaryFlashTick = 0;
    inst.baseline = true;
    if (busy != WeChatBusyState::ForegroundShown)
        inst.pendingForegroundSync = false;
    inst.foregroundAckPending = false;
}

bool WeChatSource::PollInstanceDb(WeChatInstance& inst, LoopState& loop, WeChatBusyState busy, bool mainForeground, bool flashWake)
{
    if (!inst.dbReader)
        inst.dbReader = std::make_unique<WeChatDbReader>();
    std::vector<std::pair<std::wstring, WeChatRow>> rows;
    if (inst.dbReader->Poll(inst.pid, loop.tick, rows) == WeChatDbReader::PollStatus::Ready) {
        if (!inst.usingDb) {
            inst.states.clear();
            inst.ackedUnread.clear();
            inst.badgeCredits.clear();
            inst.identity = 0;
            inst.held.clear();
            inst.baseline = false;
            inst.foregroundAckPending = false;
            inst.usingDb = true;
        }
        if (inst.state != 4)
            Log(L"wechat: reading pid %lu local database (%zu sessions)", inst.pid, rows.size());
        PublishInstanceRows(inst, loop, busy, mainForeground, rows, 4, flashWake);
        return true;
    }
    if (inst.usingDb) {
        inst.usingDb = false;
        inst.baseline = false;
        inst.foregroundAckPending = false;
        inst.states.clear();
        inst.ackedUnread.clear();
        inst.badgeCredits.clear();
        inst.identity = 0;
        inst.reading = false;
        inst.unread = 0;
        inst.state = 1;
    }
    return false;
}

void WeChatSource::PollInstance(IUIAutomation* uia, IUIAutomationCondition* cells, WeChatInstance& inst, LoopState& loop, DWORD& nextWaitMs)
{
    const bool wantDb = readDb_.load();
    if (!wantDb && inst.dbReader) {
        inst.dbReader.reset();
        if (inst.usingDb) {
            inst.states.clear();
            inst.ackedUnread.clear();
            inst.badgeCredits.clear();
            inst.identity = 0;
        }
        inst.foregroundAckPending = false;
        inst.usingDb = false;
        inst.baseline = false;
        inst.state = -1;
    }
    const WeChatBusyState busy = QueryWeChatBusyStateForPid(inst.pid);
    const bool breakCooldown = ShouldBreakWeChatCooldown(inst.prevBusy, busy);
    inst.prevBusy = busy;
    if (busy == WeChatBusyState::ForegroundShown)
        inst.pendingForegroundSync = true;
    const bool mainForeground = IsWeChatMainForeground(inst.pid, inst.lastMainHwnd);
    if (mainForeground) {
        if (!IsWindow(inst.lastMainHwnd))
            if (HWND fg = GetForegroundWindow())
                inst.lastMainHwnd = GetAncestor(fg, GA_ROOT);
        AcknowledgeWeChatUnread(inst.states, inst.ackedUnread);
        inst.badgeCredits.clear();
        inst.unread = 0;
        inst.lastForegroundTick = loop.tick;
        inst.foregroundAckPending = true;
    }
    const WeChatThrottleInput input{busy,
                                    !inst.held.empty() || inst.usingDb,
                                    inst.unread,
                                    loop.tick,
                                    inst.lastRead,
                                    inst.busyUntilTick,
                                    inst.sampledWhileBusy,
                                    inst.flashWake,
                                    inst.followUpTick,
                                    breakCooldown};
    const WeChatThrottleOutput out = EvaluateWeChatThrottle(input);
    inst.busyUntilTick = out.nextBusyUntilTick;
    inst.sampledWhileBusy = out.nextSampledWhileBusy;
    inst.followUpTick = out.nextFollowUpTick;
    if (out.waitMs) {
        nextWaitMs = std::min(nextWaitMs, out.waitMs);
        return;
    }
    const bool flashWake = std::exchange(inst.flashWake, false);
    inst.lastRead = loop.tick;
    if (wantDb && PollInstanceDb(inst, loop, busy, mainForeground, flashWake))
        return;
    std::vector<std::pair<std::wstring, WeChatRow>> rows;
    bool anyHung = false;
    bool found = ReadLiveWindowsForPid(uia, cells, loop.cache, inst.pid, rows, inst.held, inst.lastMainHwnd, anyHung);
    bool fromHeld = false;
    if (!found && !anyHung && !inst.held.empty()) {
        found = fromHeld = ReadHeldRows(loop.cache, inst.held, rows);
        if (found && inst.state != 3)
            Log(L"wechat: pid %lu window hidden, reading the %zu chats held from it", inst.pid, inst.held.size());
    }
    if (!found && !anyHung) {
        if (inst.state != 1 && (inst.lastMainHwnd != nullptr || ProcessHasWeixinDll(inst.pid)))
            Log(L"wechat: pid %lu chat list is not readable (open its window once)", inst.pid);
        inst.state = 1;
        inst.reading = inst.baseline = inst.pendingForegroundSync = false;
        if (inst.held.empty()) {
            inst.states.clear();
            inst.ackedUnread.clear();
            inst.foregroundAckPending = false;
            inst.unread = 0;
        }
        return;
    }
    if (found) {
        if (inst.state < 2 || (inst.state == 3 && !fromHeld))
            Log(L"wechat: reading pid %lu chat list (%zu chats in view)", inst.pid, rows.size());
        PublishInstanceRows(inst, loop, busy, mainForeground, rows, fromHeld ? 3 : 2, flashWake);
    } else {
        inst.reading = false;
    }
}

void WeChatSource::PublishStatus(std::set<DWORD> activeReading, std::map<DWORD, int> unreadByPid, std::map<DWORD, std::set<uint64_t>> credits,
                                 std::map<DWORD, WeChatOpenInstance> openInstances, int totalUnread)
{
    reading_ = !activeReading.empty();
    bool changed = unread_.exchange(totalUnread) != totalUnread;
    {
        std::lock_guard lock(readingMu_);
        changed |= readingPids_ != activeReading || unreadByPid_ != unreadByPid || badgeCreditsByPid_ != credits;
        readingPids_ = std::move(activeReading);
        unreadByPid_ = std::move(unreadByPid);
        badgeCreditsByPid_ = std::move(credits);
        openInstances_ = std::move(openInstances);
    }
    if (changed && badgeMsg_)
        PostMessageW(notify_, badgeMsg_, WPARAM(totalUnread), 0);
}

void WeChatSource::AddVisibleBadgeCredits(const std::vector<DWORD>& pids, int painted, std::set<uint64_t>& out) const
{
    if (painted <= 0)
        return;
    std::lock_guard lock(readingMu_);
    int sourceCount = 0;
    for (const DWORD pid : pids) {
        const auto it = unreadByPid_.find(pid);
        if (it != unreadByPid_.end())
            sourceCount += it->second;
    }
    if (sourceCount <= 0 || sourceCount > painted)
        return;
    for (const DWORD pid : pids)
        if (const auto it = badgeCreditsByPid_.find(pid); it != badgeCreditsByPid_.end())
            out.insert(it->second.begin(), it->second.end());
}

void WeChatSource::AcknowledgePid(DWORD pid)
{
    if (!pid)
        return;
    {
        std::lock_guard lock(flashMu_);
        pendingBadgeAcks_.insert(pid);
    }
    OnForegroundChanged();
}

DWORD WeChatSource::StepInstances(IUIAutomation* uia, IUIAutomationCondition* cells, IUIAutomationCacheRequest* cache, LoopState& loop, ULONGLONG tick)
{
    loop.wasRunning = true;
    std::erase_if(loop.instances, [&](const auto& kv) { return std::ranges::none_of(loop.procs, [&](const auto& p) { return p.first == kv.first; }); });
    loop.cache = cache;
    const ULONGLONG stepTick = std::max(tick, GetTickCount64());
    loop.tick = stepTick;
    int totalUnread = 0;
    int maxState = 0;
    ULONGLONG soonestFollowUp = 0;
    DWORD minThrottleWait = INFINITE;
    std::map<DWORD, ULONGLONG> pidFlashes;
    std::set<DWORD> acknowledgments;
    {
        std::lock_guard lock(flashMu_);
        pidFlashes.swap(flashByPid_);
        acknowledgments.swap(pendingBadgeAcks_);
    }
    const ULONGLONG globalFlash = globalFlash_.exchange(0);
    std::set<DWORD> activeReading;
    std::map<DWORD, int> unreadByPid;
    std::map<DWORD, std::set<uint64_t>> badgeCredits;
    std::map<DWORD, WeChatOpenInstance> openInstances;
    for (const auto& [pid, program] : loop.procs) {
        WeChatInstance& inst = loop.instances[pid];
        const auto created = WeChatProcessCreation(pid);
        if (inst.processCreated != created) {
            inst = WeChatInstance{};
            inst.processCreated = created;
        }
        inst.pid = pid;
        inst.exe = program;
        if (acknowledgments.contains(pid)) {
            AcknowledgeWeChatUnread(inst.states, inst.ackedUnread);
            inst.badgeCredits.clear();
            inst.unread = 0;
        }
        ULONGLONG newFlash = globalFlash;
        if (const auto it = pidFlashes.find(pid); it != pidFlashes.end())
            newFlash = std::max(newFlash, it->second);
        if (newFlash > inst.lastFlashAt) {
            inst.lastFlashAt = std::min(newFlash, stepTick);
            inst.openSummaryFlashTick = inst.lastFlashAt;
            inst.flashWake = true;
        }
        PollInstance(uia, cells, inst, loop, minThrottleWait);
        maxState = std::max(maxState, inst.state);
        if (inst.followUpTick)
            soonestFollowUp = soonestFollowUp ? std::min(soonestFollowUp, inst.followUpTick) : inst.followUpTick;
        if (inst.identity)
            openInstances.emplace(pid, WeChatOpenInstance{inst.identity, inst.processCreated});
        if (inst.reading) {
            activeReading.insert(pid);
            unreadByPid[pid] = inst.unread;
            if (inst.unread > 0 && !inst.badgeCredits.empty()) {
                auto& published = badgeCredits[pid];
                for (const auto& [key, credits] : inst.badgeCredits)
                    for (const auto& credit : credits)
                        published.insert(credit.id);
            }
        } else {
            inst.badgeCredits.clear();
        }
        totalUnread += inst.unread;
    }
    PublishStatus(std::move(activeReading), std::move(unreadByPid), std::move(badgeCredits), std::move(openInstances), totalUnread);
    for (Notice& notice : loop.notices) {
        const DWORD pid = notice.pid;
        const bool unread = notice.unread;
        if (PostOwned(notify_, msg_, 0, std::make_unique<Notice>(std::move(notice))) && unread)
            Log(L"wechat: new message (pid %lu)", pid);
    }
    loop.notices.clear();
    DWORD pollWait = maxState == 4 ? 1000 : maxState >= 2 ? 2000 : (maxState == 1 ? 10000 : 6000);
    if (soonestFollowUp) {
        const ULONGLONG now = GetTickCount64();
        pollWait = std::min(pollWait, now < soonestFollowUp ? DWORD(soonestFollowUp - now) : 0);
    }
    return minThrottleWait == INFINITE ? pollWait : std::min(pollWait, minThrottleWait);
}

void WeChatSource::Run()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    {
        winrt::com_ptr<IUIAutomationCondition> cells;
        winrt::com_ptr<IUIAutomationCacheRequest> cache;
        winrt::com_ptr<IUIAutomation> uia = CreateWeChatUia(stop_, wake_, cells, cache);
        LoopState loop;
        UiaWindowWake windows(wake_, L"QWindowIcon", false, true);
        while (!stop_ && uia && cells) {
            const ULONGLONG tick = GetTickCount64();
            loop.RefreshProcesses(windows, tick);
            HandlePendingOpen(uia.get(), cells.get(), loop);
            if (loop.procs.empty()) {
                if (loop.wasRunning)
                    Log(L"wechat: WeChat is not running");
                loop.wasRunning = false;
                globalFlash_ = 0;
                {
                    std::lock_guard lock(flashMu_);
                    flashByPid_.clear();
                }
                loop.instances.clear();
                PublishStatus({}, {}, {}, {}, 0);
                WaitForUiaWake(wake_, 6000);
                continue;
            }
            const DWORD waitMs = StepInstances(uia.get(), cells.get(), cache.get(), loop, tick);
            if (!stop_)
                WaitForUiaWake(wake_, waitMs);
        }
    }
    reading_ = false;
    winrt::uninit_apartment();
}

} // namespace atrium
