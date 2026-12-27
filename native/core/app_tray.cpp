// The tray's three regions at run time (resident beside the Dock's chevron, the hidden panel, the
// second tray): drags between them and onto the menu bar, the second tray's contents and when it
// steps aside, and the snapshot of the unread numbers that are on screen.
#include "app_runtime.h"

#include "app_handlers.h"
#include "bar.h"
#include "bar_tray_tasks.h"
#include "localization.h"
#include "log.h"
#include "shell/notice_coverage.h"
#include "settings_server.h"
#include "shell/displays.h"
#include "shell/notice_badges.h"
#include "shell/task_model.h"
#include "shell/tray_model.h"
#include "shell/wechat_source.h"
#include "tray_zones.h"
#include "ui/glass_menu.h"
#include "ui/menu_bar.h"
#include "ui/notifications.h"
#include "ui/second_tray.h"
#include "ui/tray_panel.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>

namespace atrium {
namespace {

constexpr UINT kExpandHoverMs = 500;

// Where the dragged icon would go. `refusal`: it cannot go there, and why.
struct TrayDragTarget {
    std::optional<tray::Zone> zone;
    std::optional<TrayIcon> before;
    RECT line{};
    std::wstring refusal;
    bool unseen = false; // the refusal shows no mark while dragging, only when released there
    bool panel = false, chevron = false;
};

// What decides the other tray entries: a change lays them out again.
struct TrayArrangement {
    std::vector<PinnedApp> resident, hidden, second;
    std::vector<std::wstring> held; // registrations the second tray shows now
    bool operator==(const TrayArrangement&) const = default;
};

// What a drag's moves ask again and again, each answer resolving the saved pins against the disk:
// asked once per drag, and afresh at the drop.
struct DragFacts {
    std::wstring icon; // the dragged registration they belong to
    std::optional<bool> movable, residentRoom, secondRoom;
    std::optional<std::set<std::wstring>> shownHidden, savedHidden, pinnable; // registrations
};

struct TrayRegionState {
    std::unique_ptr<TrayDropMarker> marker;
    TrayArrangement arranged;
    std::vector<TaskItem> tasks; // every task, at the last sync
    std::map<std::wstring, std::vector<DWORD>> secondReaders; // the WeChat readers behind each held task's number
    UINT_PTR syncTimer = 0, badgeTimer = 0, expandTimer = 0;
    RECT expandOver{}; // the chevron the drag rests on
    Bar* expandBar = nullptr;
    bool expanded = false; // the drag opened the panel: it closes it again
    bool syncing = false;
    bool covered = false; // the second tray stepped aside at the last sync
    DragFacts drag;
} g_regions;

std::vector<TrayIcon> LiveTray() { return g_app.tray ? g_app.tray->Icons() : std::vector<TrayIcon>{}; }

const TrayIcon* FindLive(const std::vector<TrayIcon>& icons, const TrayIcon& icon)
{
    const auto it = std::ranges::find_if(icons, [&](const TrayIcon& now) { return SameLiveTrayIcon(icon, now); });
    return it == icons.end() ? nullptr : &*it;
}

bool SecondTrayHolds(const TrayIcon& icon) { return g_app.secondTray && g_app.secondTray->Holds(icon); }

std::wstring RegistrationKey(const TrayIcon& icon)
{
    if (!icon.hostKey.empty())
        return icon.hostKey + L'|' + std::to_wstring(icon.hostedRegistration.pid) + L'|' +
               std::to_wstring(reinterpret_cast<uintptr_t>(icon.hostedRegistration.hwnd));
    std::wstring key = icon.recordId + L'|' + icon.exe + L'|' + std::to_wstring(icon.shell.window);
    for (const int part : icon.runtimeId)
        key += L'.' + std::to_wstring(part);
    return key;
}

// Resolving saved pins reads files (links, final paths); the regions are asked for on every task
// change and layout. They only differ when the saved lists, the presented icons or the tray do.
struct ZoneMemo {
    std::vector<PinnedApp> resident, hidden, second;
    std::vector<std::wstring> tray, held;
    bool secondTray = true, onlyHeld = false;
    std::array<std::vector<size_t>, 3> at; // resident, hidden, second, as indices into the icons
};

tray::Zones ZonesFor(const std::vector<TrayIcon>& icons, bool onlyHeld)
{
    static std::array<std::optional<ZoneMemo>, 2> memos;
    const Settings& shown = g_app.displaySettings;
    ZoneMemo key{shown.trayPins, shown.trayHiddenOrder, shown.secondTrayPins, {}, {}, shown.secondTray, onlyHeld, {}};
    for (const TrayIcon& icon : icons)
        key.tray.push_back(RegistrationKey(icon) + L'|' + icon.exe + L'|' + icon.packageFamily + L'|' + std::to_wstring(icon.OwnerPid()) +
                           (icon.trustedIdentity ? L'1' : L'0') + (icon.weakTrayPinTarget ? L'1' : L'0'));
    if (onlyHeld && g_app.secondTray)
        for (const SecondTrayItem& item : g_app.secondTray->PresentedItems())
            key.held.push_back(RegistrationKey(*item.icon));
    auto& memo = memos[onlyHeld ? 1 : 0];
    if (!memo || memo->resident != key.resident || memo->hidden != key.hidden || memo->second != key.second || memo->tray != key.tray ||
        memo->held != key.held || memo->secondTray != key.secondTray) {
        Settings s;
        s.secondTray = key.secondTray;
        s.trayPins = key.resident;
        s.trayHiddenOrder = key.hidden;
        for (const PinnedApp& pin : key.second) {
            const auto* icon = onlyHeld ? tray::ResolveZonePin(icons, pin, GetCurrentProcessId()) : nullptr;
            if (!onlyHeld || (icon && SecondTrayHolds(*icon)))
                s.secondTrayPins.push_back(pin);
        }
        const auto zones = tray::ResolveZones(s, icons, GetCurrentProcessId());
        const auto indices = [&](const std::vector<const TrayIcon*>& zone) {
            std::vector<size_t> out;
            for (const TrayIcon* icon : zone)
                out.push_back(size_t(icon - icons.data()));
            return out;
        };
        key.at = {indices(zones.resident), indices(zones.hidden), indices(zones.second)};
        memo = std::move(key);
    }
    tray::Zones zones;
    const std::array into{&zones.resident, &zones.hidden, &zones.second};
    for (size_t z = 0; z < into.size(); ++z)
        for (const size_t i : memo->at[z])
            into[z]->push_back(&icons[i]);
    return zones;
}

// The regions as the entries are showing them: an icon the second tray has not presented (yet, any
// more, or at all while it steps aside) stays in its normal place.
tray::Zones CurrentZones(const std::vector<TrayIcon>& icons) { return ZonesFor(icons, true); }

// The regions as saved, whatever the second tray is presenting.
tray::Zones SavedZones(const std::vector<TrayIcon>& icons) { return ZonesFor(icons, false); }

// --- The second tray ----------------------------------------------------------------------------

std::vector<SecondTrayItem> SecondTrayItems(const std::vector<TrayIcon>& icons, const std::vector<TaskItem>* allTasks)
{
    const Settings& s = g_app.displaySettings;
    std::vector<SecondTrayItem> items;
    g_regions.secondReaders.clear();
    g_regions.tasks.clear();
    if (!s.secondTray || s.secondTrayPins.empty() || !g_app.displaysReady)
        return items;
    const auto zones = SavedZones(icons);
    if (zones.second.empty())
        return items;
    for (const TrayIcon* live : zones.second) {
        auto icon = std::make_shared<TrayIcon>(*live);
        icon->strictPinnedClick = true; // its clicks act on this registration only
        icon->flashing = g_app.trayPanel ? g_app.trayPanel->HasAttention(*live) : live->flashing;
        SecondTrayItem item;
        item.attention = icon->flashing;
        item.badge = s.barBadges ? TrayIconBadge(*live) : 0;
        item.icon = std::move(icon);
        items.push_back(std::move(item));
    }
    if (!g_app.tasks)
        return items;
    g_regions.tasks = allTasks ? *allTasks : g_app.tasks->Snapshot(true);
    const std::vector<TaskItem>& all = g_regions.tasks;
    for (const TaskItem& task : BadgedTasks(all, g_regions.secondReaders)) {
        const int at = FindSecondTrayTask(task, zones.second, all, icons);
        if (at < 0)
            continue;
        SecondTrayItem& item = items[size_t(at)];
        item.tasks.emplace_back(task.key, task.badge);
        item.attention |= task.attention;
        item.badge = std::max(item.badge, task.badge); // one app-wide count, seen twice, is not added up
        if (!task.windows.empty()) {
            item.running = true;
            if (!item.window || (task.active && !item.active))
                item.window = task.windows.front();
            item.active |= task.active;
        }
    }
    return items;
}

// It steps aside for a game and for a full screen app on its display, whatever the taskbar is set to
// do over one.
bool SecondTrayCovered()
{
    if (g_app.gamePause.paused)
        return true;
    const HMONITOR monitor = ResolveDisplay(CachedDisplays(), g_app.displaySettings.secondTrayDisplay);
    return FullScreenInFront(monitor) || ExclusiveD3dInFront(monitor);
}

void CALLBACK SyncLater(HWND, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(nullptr, timer);
    g_regions.syncTimer = 0;
    SyncSecondTray();
}

// --- Unread numbers on screen -------------------------------------------------------------------

std::vector<DWORD> ReadingNow(const std::map<std::wstring, std::vector<DWORD>>& readers, const std::wstring& task)
{
    std::vector<DWORD> pids;
    if (const auto found = readers.find(task); found != readers.end())
        for (const DWORD pid : found->second)
            if (g_app.wechat && g_app.wechat->ReadingPid(pid) && g_app.wechat->UnreadForPid(pid) > 0)
                pids.push_back(pid);
    return pids;
}

// One number on one icon, and where it could have come from.
struct NumberSource {
    int count = 0;
    VisibleNoticeBadge proof;
};

NumberSource TaskSource(const std::wstring& task, int count, const std::map<std::wstring, std::vector<DWORD>>& readers)
{
    NumberSource source{count, {}};
    // The key names a generic Windows count only when this number contains it.
    if (const int generic = g_app.noticeBadges.CountFor(task); generic > 0 && generic <= count)
        source.proof.taskKey = task;
    source.proof.wechatPids = ReadingNow(readers, task);
    return source;
}

NumberSource TraySource(const TrayIcon& icon)
{
    NumberSource source;
    std::vector<DWORD> readers;
    source.count = TrayIconBadge(icon, &readers);
    if (const int generic = notice_badges::TrayBadgeCount(g_app.noticeBadges, icon); generic > 0 && generic <= source.count)
        source.proof.trayKey = notice_badges::TrayBadgeKey(icon);
    source.proof.wechatPids = std::move(readers);
    return source;
}

// Whether this source stands for a notice at the painted number (the coverage side's own test).
bool Vouches(const VisibleNoticeBadge& proof, int painted)
{
    std::set<uint64_t> covered;
    g_app.noticeBadges.AddVisibleCredits(proof.taskKey, proof.trayKey, painted, covered);
    if (g_app.wechat && !proof.wechatPids.empty())
        g_app.wechat->AddVisibleBadgeCredits(proof.wechatPids, painted, covered);
    return !covered.empty();
}

void AddProof(std::vector<VisibleNoticeBadge>& out, int painted, std::vector<NumberSource> sources)
{
    std::vector<TrayBadgeSource> candidates;
    for (const NumberSource& source : sources)
        candidates.push_back({source.count, source.count == painted && Vouches(source.proof, painted)});
    if (const auto winner = WinningBadgeSource(painted, candidates)) {
        VisibleNoticeBadge badge = std::move(sources[*winner].proof);
        badge.count = painted;
        out.push_back(std::move(badge));
    }
}

// Every number painted now: on the taskbars on screen and on the second tray. Hidden, tucked away
// and overflowed icons offer nothing.
std::vector<VisibleNoticeBadge> VisibleBadges()
{
    std::vector<VisibleNoticeBadge> out;
    ForBars([&](const Bar& bar) {
        for (const BarPaintedBadge& painted : bar.PaintedBadges()) {
            std::vector<NumberSource> sources;
            if (painted.tray) {
                sources.push_back(TraySource(*painted.tray));
                for (const auto& [task, count] : painted.merged)
                    sources.push_back(TaskSource(task, count, g_app.wechatReaders));
            } else {
                sources.push_back(TaskSource(painted.task, painted.count, g_app.wechatReaders));
            }
            AddProof(out, painted.count, std::move(sources));
        }
    });
    if (g_app.secondTray)
        for (const SecondTrayItem& item : g_app.secondTray->PresentedItems()) {
            if (item.badge <= 0)
                continue;
            std::vector<NumberSource> sources{TraySource(*item.icon)};
            for (const auto& [task, count] : item.tasks)
                sources.push_back(TaskSource(task, count, g_regions.secondReaders));
            AddProof(out, item.badge, std::move(sources));
        }
    return out;
}

void CALLBACK PublishBadges(HWND, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(nullptr, timer);
    g_regions.badgeTimer = 0;
    ApplyVisibleNoticeBadges(VisibleBadges());
}

// --- Drags --------------------------------------------------------------------------------------

bool HasRoom(const std::vector<PinnedApp>& pins, const std::vector<TrayIcon>& icons, const TrayIcon& moving)
{
    if (pins.size() < Settings::kMaxTrayPins)
        return true;
    return std::ranges::any_of(pins, [&](const PinnedApp& pin) { return tray::ResolveZonePin(icons, pin, GetCurrentProcessId()) == &moving; });
}

// The panel lists the hidden icons (and, opened elsewhere than the Dock, the resident ones): the
// drop goes before the next hidden icon the saved order can name. False: the place is before an icon
// only borrowed from the second tray while that steps aside, which the saved hidden order cannot name.
bool HiddenAnchor(const std::vector<TrayIcon>& icons, const std::vector<TrayIcon>& listed, size_t index, std::optional<TrayIcon>& before)
{
    DragFacts& facts = g_regions.drag;
    if (!facts.shownHidden) {
        facts.shownHidden.emplace(), facts.savedHidden.emplace(), facts.pinnable.emplace();
        for (const TrayIcon* icon : CurrentZones(icons).hidden) {
            facts.shownHidden->insert(RegistrationKey(*icon));
            if (tray_detail::TrayPinForIcon(icons, *icon, GetCurrentProcessId()))
                facts.pinnable->insert(RegistrationKey(*icon));
        }
        for (const TrayIcon* icon : SavedZones(icons).hidden)
            facts.savedHidden->insert(RegistrationKey(*icon));
    }
    for (size_t i = index; i < listed.size(); ++i) {
        const TrayIcon* live = FindLive(icons, listed[i]);
        const std::wstring key = live ? RegistrationKey(*live) : std::wstring{};
        if (!live || !facts.shownHidden->contains(key))
            continue;
        if (!facts.savedHidden->contains(key))
            return false;
        if (facts.pinnable->contains(key)) {
            before = *live;
            break;
        }
    }
    return true;
}

TrayDragTarget TargetAt(const TrayIcon& icon, POINT at)
{
    TrayDragTarget target;
    const auto icons = LiveTray();
    if (g_regions.drag.icon != RegistrationKey(icon))
        g_regions.drag = DragFacts{RegistrationKey(icon)};
    if (g_app.secondTray) {
        if (const auto drop = g_app.secondTray->DropAt(at)) {
            target.zone = tray::Zone::Second;
            const auto& shown = g_app.secondTray->Items();
            if (drop->index < shown.size())
                target.before = *shown[drop->index].icon;
            target.line = drop->line;
        }
    }
    if (!target.zone && g_app.trayPanel) {
        if (const auto drop = g_app.trayPanel->DropAt(at)) {
            target.panel = true;
            if (!HiddenAnchor(icons, g_app.trayPanel->Icons(), drop->index, target.before)) {
                target.refusal = Tr(L"This icon can't be moved");
                target.unseen = true;
                return target;
            }
            target.zone = tray::Zone::Hidden;
            target.line = drop->line;
        }
    }
    if (!target.zone)
        ForBars([&](const Bar& bar) {
            if (target.zone || !target.refusal.empty())
                return;
            const auto drop = bar.TrayDropAt(at);
            if (!drop)
                return;
            if (drop->sideBar) {
                target.refusal = Tr(L"Only bottom taskbars can keep tray icons");
                return;
            }
            target.zone = drop->chevron ? tray::Zone::Hidden : tray::Zone::Resident;
            target.chevron = drop->chevron;
            if (drop->before)
                target.before = *drop->before;
            target.line = drop->line;
        });
    if (!target.zone)
        return target;
    const TrayIcon* live = FindLive(icons, icon);
    DragFacts& facts = g_regions.drag;
    if (live && !facts.movable)
        facts.movable = tray_detail::TrayPinForIcon(icons, *live, GetCurrentProcessId()).has_value();
    if (!live || !*facts.movable) {
        target.refusal = Tr(L"This icon can't be moved");
    } else if (*target.zone != tray::Zone::Hidden) {
        const bool second = *target.zone == tray::Zone::Second;
        auto& room = second ? facts.secondRoom : facts.residentRoom;
        if (!room)
            room = HasRoom(second ? g_app.displaySettings.secondTrayPins : g_app.displaySettings.trayPins, icons, *live);
        if (!*room)
            target.refusal = TrFormat(L"Up to %d icons here", int(Settings::kMaxTrayPins));
    }
    if (!target.refusal.empty())
        target.zone.reset();
    return target;
}

void StopExpandTimer()
{
    if (g_regions.expandTimer)
        KillTimer(nullptr, g_regions.expandTimer);
    g_regions.expandTimer = 0, g_regions.expandBar = nullptr, g_regions.expandOver = {};
}

// The drag rested on a taskbar's chevron: its hidden icons open, without taking the drag's focus.
void CALLBACK Expand(HWND, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(nullptr, timer);
    g_regions.expandTimer = 0;
    Bar* over = std::exchange(g_regions.expandBar, nullptr);
    POINT at{};
    if (!over || !g_app.trayPanel || g_app.trayPanel->Visible() || !GetCursorPos(&at) || !PtInRect(&g_regions.expandOver, at))
        return;
    ForBars([&](Bar& bar) {
        if (&bar != over)
            return;
        const RECT anchor = bar.TrayEntryRect();
        if (IsRectEmpty(&anchor))
            return;
        const auto dockBarId = bar.Edge() == BarEdge::Bottom ? bar.DropBarId() : 0;
        g_app.activeMenuBar = nullptr;
        g_app.activeBar = &bar;
        g_app.trayPanel->Open(anchor, bar.BarRect(), GetForegroundWindow(), dockBarId, bar.VisibleTrayTargets(), false);
        g_regions.expanded = true;
        if (g_app.notes)
            g_app.notes->PanelsChanged();
    });
}

void WatchChevron(POINT at)
{
    if (!g_app.trayPanel || g_app.trayPanel->Visible()) {
        StopExpandTimer();
        return;
    }
    Bar* over = nullptr;
    RECT chevron{};
    ForBars([&](Bar& bar) {
        const RECT r = bar.TrayEntryRect();
        if (!over && bar.Seen() && PtInRect(&r, at))
            over = &bar, chevron = r;
    });
    if (over == g_regions.expandBar && g_regions.expandTimer)
        return;
    StopExpandTimer();
    if (!over)
        return;
    g_regions.expandBar = over, g_regions.expandOver = chevron;
    g_regions.expandTimer = SetTimer(nullptr, 0, kExpandHoverMs, Expand);
}

void EndDragFeedback(bool keepPanel)
{
    g_regions.drag = {};
    StopExpandTimer();
    if (g_regions.marker)
        g_regions.marker->Hide();
    if (std::exchange(g_regions.expanded, false) && !keepPanel && g_app.trayPanel)
        g_app.trayPanel->Close();
}

} // namespace

void DragTrayIcon(const TrayIcon& icon, POINT at)
{
    MoveTrayIconToMenuBar(icon, at); // the icon under the pointer, and the menu bars' own insertion preview
    WatchChevron(at);
    const TrayDragTarget target = TargetAt(icon, at);
    if (!g_regions.marker)
        return;
    if (!target.refusal.empty() && !target.unseen)
        g_regions.marker->Reject(at, target.refusal);
    else if (target.zone)
        g_regions.marker->Line(target.line);
    else
        g_regions.marker->Hide();
}

// True: the hidden panel, if the drag came from it, closes.
bool DropTrayIcon(const TrayIcon& icon, POINT at)
{
    g_regions.drag = {}; // the drop is judged on what is true now
    const TrayDragTarget target = TargetAt(icon, at);
    const auto icons = LiveTray();
    const bool live = FindLive(icons, icon) != nullptr;
    if (target.zone && live) {
        ForMenuBars([](MenuBar& bar) { bar.CancelAppDrop(); });
        SharedMenuBarDragOverlay().Drop(POINT{(target.line.left + target.line.right) / 2, (target.line.top + target.line.bottom) / 2});
        EndDragFeedback(target.panel);
        const bool onItself = target.before && SameLiveTrayIcon(*target.before, icon);
        if (!onItself && (!g_app.server || !g_app.server->MoveTrayIcon(icon, *target.zone, target.before ? &*target.before : nullptr))) {
            Log(L"tray: could not move an icon to the %s region; the saved order is unchanged", tray::ZoneName(*target.zone));
            if (g_regions.marker)
                g_regions.marker->Flash(at, Tr(L"This icon can't be moved"));
        }
        return target.chevron;
    }
    // A menu bar keeps its own drop target.
    if (live && target.refusal.empty()) {
        EndDragFeedback(false);
        return DropTrayIconOnMenuBar(icon, at);
    }
    CancelTrayDrag();
    if (!target.refusal.empty() && g_regions.marker)
        g_regions.marker->Flash(at, target.refusal);
    return false;
}

void CancelTrayDrag()
{
    CancelTrayMenuBarDrag();
    EndDragFeedback(false);
}

void QueueSecondTraySync()
{
    if (g_app.secondTray && !g_regions.syncTimer)
        g_regions.syncTimer = SetTimer(nullptr, 0, USER_TIMER_MINIMUM, SyncLater);
}

void QueueBadgeSnapshot()
{
    if (g_app.notes && !g_regions.badgeTimer)
        g_regions.badgeTimer = SetTimer(nullptr, 0, USER_TIMER_MINIMUM, PublishBadges);
}

void SyncSecondTray(const std::vector<TaskItem>* allTasks)
{
    if (!g_app.secondTray || g_regions.syncing)
        return;
    g_regions.syncing = true;
    const Settings& s = g_app.displaySettings;
    const auto icons = LiveTray();
    auto items = SecondTrayItems(icons, allTasks);
    const bool covered = !items.empty() && SecondTrayCovered();
    g_regions.covered = covered;
    g_app.secondTray->Update(s, std::move(items), CachedDisplays(), covered);
    if (g_app.notes)
        g_app.notes->TrayChanged();

    TrayArrangement now{s.trayPins, s.trayHiddenOrder, s.secondTrayPins, {}};
    for (const SecondTrayItem& item : g_app.secondTray->PresentedItems())
        now.held.push_back(RegistrationKey(*item.icon));
    if (now != g_regions.arranged) {
        const bool heldChanged = now.held != g_regions.arranged.held;
        g_regions.arranged = std::move(now);
        // Laid out again: the icons the second tray holds leave the other entries, or come back.
        ForBars([&](Bar& bar) {
            bar.TrayChanged();
            if (heldChanged)
                bar.Relayout();
        });
        if (g_app.trayPanel)
            g_app.trayPanel->Reload();
    }
    QueueBadgeSnapshot();
    g_regions.syncing = false;
}

void RemoveHeldByTray(std::vector<TaskItem>& items)
{
    if (!g_app.secondTray)
        return;
    const auto presented = g_app.secondTray->PresentedItems();
    if (presented.empty())
        return;
    std::vector<const TrayIcon*> held;
    for (const SecondTrayItem& item : presented)
        held.push_back(item.icon.get());
    const auto icons = LiveTray();
    std::erase_if(items, [&](const TaskItem& task) { return FindSecondTrayTask(task, held, g_regions.tasks, icons) >= 0; });
}

std::optional<RECT> SecondTraySlot(HWND window)
{
    if (!g_app.secondTray || !g_app.secondTray->Shown())
        return std::nullopt;
    for (const TaskItem& task : g_regions.tasks)
        if (std::ranges::find(task.windows, window) != task.windows.end())
            return g_app.secondTray->SlotOf(task.key);
    return std::nullopt;
}

std::vector<std::shared_ptr<const TrayIcon>> ResidentTrayIcons()
{
    std::vector<std::shared_ptr<const TrayIcon>> kept;
    const auto icons = LiveTray();
    for (const TrayIcon* match : CurrentZones(icons).resident) {
        auto pin = std::make_shared<TrayIcon>(*match);
        pin->strictPinnedClick = true;
        pin->flashing = g_app.trayPanel ? g_app.trayPanel->HasAttention(*match) : match->flashing;
        kept.push_back(std::move(pin));
    }
    return kept;
}

void InitializeTrayRegions(HINSTANCE instance)
{
    g_regions.marker = std::make_unique<TrayDropMarker>(instance);
    g_app.secondTray = std::make_unique<SecondTray>(instance);
    SecondTray& second = *g_app.secondTray;
    second.onClick = [](const SecondTrayItem& item, RECT cell, bool right) {
        if (g_app.menu)
            g_app.menu->Close();
        if (g_app.trayPanel)
            g_app.trayPanel->ActivateIcon(*item.icon, cell, right, item.window, true);
    };
    second.onHover = [](const TrayIcon* icon, RECT cell) {
        if (g_app.tray)
            g_app.tray->Hover(icon, cell);
    };
    second.onIconDrag = DragTrayIcon;
    second.onIconDrop = [](const TrayIcon& icon, POINT at) { DropTrayIcon(icon, at); };
    second.onIconDragCancel = CancelTrayDrag;
    second.onPlace = [](const std::wstring& display, int x, int y) {
        return g_app.server && g_app.server->Modify([&](Settings& s) {
            s.secondTrayDisplay = display;
            s.secondTrayX = x;
            s.secondTrayY = y;
        });
    };
    second.onPresentedChanged = QueueSecondTraySync;
    second.onMoved = [] {
        if (g_app.notes)
            g_app.notes->TrayChanged();
    };
    second.onRefresh = [] {
        if (!g_app.secondTray->Items().empty() && SecondTrayCovered() != g_regions.covered)
            SyncSecondTray();
    };
    if (g_app.trayPanel) {
        g_app.trayPanel->onIconDrag = DragTrayIcon;
        g_app.trayPanel->onIconDrop = DropTrayIcon;
        g_app.trayPanel->onIconDragCancel = CancelTrayDrag;
        g_app.trayPanel->arrange = [](std::vector<TrayIcon> icons) {
            const auto zones = CurrentZones(icons);
            return ArrangeTrayPanel(icons, zones.hidden, zones.second);
        };
    }
}

void ShutdownTrayRegions()
{
    StopExpandTimer();
    for (UINT_PTR* timer : {&g_regions.syncTimer, &g_regions.badgeTimer})
        if (*timer)
            KillTimer(nullptr, std::exchange(*timer, 0));
    g_app.secondTray.reset();
    g_regions.marker.reset();
}

} // namespace atrium
