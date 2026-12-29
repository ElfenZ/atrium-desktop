// The listener's snapshot layer, driven by a synthetic WPN store.
//
// Real production code exercised here:
//   * ReadWpnToastSignature / ReadWpnShmStamp / IsWpnDatabaseFile (shell/notification_listener.cpp)
//     - the signature gate ExecutePoll uses before reading, the WAL-index stamp CheckShmHeader uses,
//       and the directory-change filter WpnDirWatcher applies.
//   * WpnChangeDeadline / NextWpnWaitMs / WpnFailureBackoffMs / ShouldLogWpnFailure (same file, header)
//     - debounce, fallback-poll cadence and failure backoff.
//   * DiffGoneToasts + SeenToast (same file) - withdrawals for toasts that left the store.
//   * notification::AddExternalId / HasExternalId / WithdrawNotice (ui/notifications.cpp)
//     - the identity rules behind "one card per sender toast".
//
// Replica: PollOnce lives in an anonymous namespace and needs a live
// winrt::UserNotificationListener, so Poll() below restates its per-toast rules and is marked
// REPLICA at each rule with the production line it mirrors. Nothing here reads or writes a real
// Windows notification.
#include "harness.h"
#include "wpn_store.h"

#include "shell/notification_listener.h"
#include "ui/notification_layout.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace atrium;

namespace {

// REPLICA: TextOf() concatenates each text element followed by L"\x1f"; PollOnce hashes that string.
std::wstring ToastText(const poc::SyntheticToast& t) { return t.text + L"\x1f"; }
size_t ToastHash(const poc::SyntheticToast& t) { return std::hash<std::wstring>{}(ToastText(t)); }

struct PollResult {
    int posts = 0;
    int withdrawals = 0;
    std::vector<uint32_t> postedIds;
    std::vector<uint32_t> withdrawnIds;
    bool active = false;
};

// One poll of ExecutePoll -> PollOnce, minus WinRT. `readIsDue` is the production signature gate:
// ExecutePoll returns before PollOnce when the WpnToastSignature did not change.
PollResult Poll(const std::vector<poc::SyntheticToast>& store, std::map<uint32_t, SeenToast>& seen, bool& first, int& postedCounter, bool notifyAlways = false,
                const std::function<bool(const SeenToast&)>& senderInFront = {}, bool readIsDue = true)
{
    PollResult out;
    if (!readIsDue)
        return out;
    std::map<uint32_t, SeenToast> now;
    for (const poc::SyntheticToast& t : store) {
        const auto old = seen.find(t.id);
        const bool known = old != seen.end();
        // REPLICA of PollOnce: `const size_t hash = first && !recent ? 0 : std::hash<...>{}(TextOf(un));`
        // (all synthetic toasts are "recent", so the hash is always the text).
        const size_t hash = ToastHash(t);
        SeenToast& entry = now[t.id];
        entry = {hash, known && old->second.posted, known ? old->second.app : L"", known ? old->second.appId : L""};
        // REPLICA: `if (first || (old != seen.end() && old->second.hash == hash)) continue;`
        if (first || (known && old->second.hash == hash))
            continue;
        // REPLICA: `if (n.title.empty() && n.body.empty()) continue;`
        if (t.text.empty())
            continue;
        entry.app = t.app;
        entry.appId = t.appId;
        entry.posted = true;
        ++postedCounter;
        out.postedIds.push_back(t.id);
    }
    // Production call.
    for (const Notice& gone : DiffGoneToasts(seen, now, first, notifyAlways, senderInFront))
        out.withdrawnIds.push_back(gone.externalId);
    out.posts = int(out.postedIds.size());
    out.withdrawals = int(out.withdrawnIds.size());
    out.active = std::ranges::any_of(now, [](const auto& kv) { return kv.second.posted; });
    seen = std::move(now);
    first = false;
    return out;
}

struct StoreFixture {
    poc::SyntheticWpnStore store;
    std::wstring dir;
    explicit StoreFixture(const wchar_t* name)
    {
        dir = poc::ResetCaseDir(name);
        CHECK_MSG(!dir.empty(), "a fresh directory for this test");
        if (!dir.empty())
            CHECK_MSG(store.Open(dir), "synthetic store opens at " + poc::Narrow(dir));
    }
};

} // namespace

POC_TEST("wpn-store", SyntheticStoreIsReadableByProductionReaders)
{
    StoreFixture fx(L"wpn_store_shape");
    CHECK(fx.store.Insert({.id = 11, .text = L"first", .appId = L"Poc.Sender", .app = L"Poc"}));
    CHECK(fx.store.Insert({.id = 12, .text = L"second", .appId = L"Poc.Sender", .app = L"Poc"}));
    // A running WpnUserService keeps its store in WAL mode: -wal and -shm exist beside the database.
    CHECK_MSG(GetFileAttributesW(fx.store.WalPath().c_str()) != INVALID_FILE_ATTRIBUTES, "wpndatabase.db-wal exists");
    CHECK_MSG(GetFileAttributesW(fx.store.ShmPath().c_str()) != INVALID_FILE_ATTRIBUTES, "wpndatabase.db-shm exists");

    const auto sig = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(sig.has_value(), "ReadWpnToastSignature reads the synthetic store");
    if (sig)
        CHECK_EQ(sig->count, 2);
    const auto stamp = ReadWpnShmStamp(fx.store.ShmPath());
    CHECK_MSG(stamp.has_value(), "ReadWpnShmStamp accepts the WAL-index header (hdr1 == hdr2)");

    const auto rows = fx.store.ReadAll();
    CHECK_EQ(int(rows.size()), 2);
    if (!rows.empty())
        CHECK_EQ(rows.front().text, std::wstring(L"first"));
}

POC_TEST("wpn-store", SignatureIsTheChangeGate)
{
    StoreFixture fx(L"wpn_signature_gate");
    CHECK(fx.store.Insert({.id = 21, .text = L"hello", .appId = L"Poc.Sender", .app = L"Poc"}));
    const auto s0 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK(s0.has_value());

    const auto s1 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(s1.has_value() && *s1 == *s0, "an unchanged store has an equal WpnToastSignature (ExecutePoll returns early)");

    CHECK(fx.store.Insert({.id = 22, .text = L"world", .appId = L"Poc.Sender", .app = L"Poc"}));
    const auto s2 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(s2.has_value() && !(*s2 == *s0), "a new toast changes the signature (poll is due)");
    if (s2)
        CHECK_EQ(s2->count, 2);

    CHECK(fx.store.UpdateText(22, L"world, edited"));
    const auto s3 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(s3.has_value() && !(*s3 == *s2), "an in-place update of a toast changes the signature");

    CHECK(fx.store.Exec("DELETE FROM Notification WHERE Id = 22;"));
    const auto s4 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK(s4.has_value());
    if (s4)
        CHECK_EQ(s4->count, 1);

    const auto w0 = ReadWpnShmStamp(fx.store.ShmPath());
    CHECK_MSG(w0.has_value(), "WAL-index stamp readable after commits");
    CHECK(fx.store.Insert({.id = 23, .text = L"third", .appId = L"Poc.Sender", .app = L"Poc"}));
    const auto w1 = ReadWpnShmStamp(fx.store.ShmPath());
    CHECK_MSG(w1.has_value() && w0.has_value() && !(*w1 == *w0), "a WAL commit changes the WAL-index stamp (CheckShmHeader's trigger)");

    // The signature only covers toast rows (the query is `Type LIKE 'toast%'`), so a store write that
    // adds no toast does not make ExecutePoll read the notification platform again.
    const auto beforeNonToast = ReadWpnToastSignature(fx.store.DbPath());
    CHECK(fx.store.Insert({.id = 24, .text = L"a tile, not a toast", .appId = L"Poc.Sender", .app = L"Poc", .type = L"tile"}));
    const auto afterNonToast = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(beforeNonToast.has_value() && afterNonToast.has_value() && *afterNonToast == *beforeNonToast,
              "a non-toast row does not change the toast signature");
}

POC_TEST("wpn-store", UnreadableStoreIsNulloptNotAnEmptySignature)
{
    const std::wstring dir = poc::ResetCaseDir(L"wpn_unreadable");
    const std::wstring db = dir + L"\\wpndatabase.db";
    CHECK(poc::SyntheticWpnStore::WriteForeignSchema(db));
    CHECK_MSG(!ReadWpnToastSignature(db).has_value(), "a schema without the Notification table -> nullopt");
    CHECK_MSG(!ReadWpnToastSignature(L"").has_value(), "empty path -> nullopt");
    CHECK_MSG(!ReadWpnToastSignature(dir + L"\\missing.db").has_value(), "missing file -> nullopt");
    CHECK_MSG(!ReadWpnShmStamp(dir + L"\\missing.db-shm").has_value(), "missing -shm -> nullopt");
    // A -shm shorter than the 96-byte index header (no valid hdr1/hdr2 pair) is rejected too.
    const std::wstring shortShm = dir + L"\\short.db-shm";
    HANDLE h = CreateFileW(shortShm.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
        const char junk[10] = {};
        DWORD wrote = 0;
        WriteFile(h, junk, sizeof(junk), &wrote, nullptr);
        CloseHandle(h);
    }
    CHECK_MSG(!ReadWpnShmStamp(shortShm).has_value(), "truncated -shm -> nullopt");
}

POC_TEST("listener-snapshot", FirstReadIsBaselineThenNewAndUpdated)
{
    StoreFixture fx(L"listener_baseline");
    CHECK(fx.store.Insert({.id = 31, .text = L"already here A", .appId = L"Poc.Sender", .app = L"Poc"}));
    CHECK(fx.store.Insert({.id = 32, .text = L"already here B", .appId = L"Poc.Sender", .app = L"Poc"}));
    CHECK(fx.store.Insert({.id = 33, .text = L"already here C", .appId = L"Poc.Sender", .app = L"Poc"}));

    std::map<uint32_t, SeenToast> seen;
    bool first = true;
    int postedCounter = 0;
    const auto sig0 = ReadWpnToastSignature(fx.store.DbPath());

    // Round 0: three toasts already sit in the notification centre when Atrium starts. The first read
    // records them and posts nothing (PollOnce skips every toast while `first`).
    const PollResult r0 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r0.posts, 0);
    CHECK_EQ(postedCounter, 0);
    CHECK_EQ(int(seen.size()), 3);
    CHECK_MSG(std::ranges::all_of(seen, [](const auto& kv) { return !kv.second.posted; }), "baseline toasts are recorded as seen, not posted");
    CHECK_MSG(!r0.active, "no active card after the baseline read");

    // Round 1: one new toast and one updated in place.
    CHECK(fx.store.Insert({.id = 34, .text = L"brand new D", .appId = L"Poc.Sender", .app = L"Poc"}));
    CHECK(fx.store.UpdateText(32, L"already here B, edited"));
    const auto sig1 = ReadWpnToastSignature(fx.store.DbPath());
    const bool due1 = sig1.has_value() && sig0.has_value() && !(*sig1 == *sig0);
    CHECK_MSG(due1, "the store changed, so the signature gate lets the read through");
    const PollResult r1 = Poll(fx.store.ReadAll(), seen, first, postedCounter, false, {}, due1);
    CHECK_EQ(r1.posts, 2);
    CHECK_MSG(std::ranges::find(r1.postedIds, 34u) != r1.postedIds.end(), "the new toast is posted");
    CHECK_MSG(std::ranges::find(r1.postedIds, 32u) != r1.postedIds.end(), "the updated toast is posted again");
    CHECK_MSG(r1.active, "a posted card is active");
    CHECK_EQ(int(seen.size()), 4);

    // Round 2: nothing changed. The signature gate stops ExecutePoll before PollOnce.
    const auto sig2 = ReadWpnToastSignature(fx.store.DbPath());
    CHECK_MSG(sig2.has_value() && sig1.has_value() && *sig2 == *sig1, "unchanged store keeps the signature");
    const bool due = !(sig1.has_value() && sig2.has_value() && *sig1 == *sig2);
    const PollResult r2 = Poll(fx.store.ReadAll(), seen, first, postedCounter, false, {}, due);
    CHECK_EQ(r2.posts, 0);
    CHECK_EQ(postedCounter, 2);

    // Round 3: the same rows read again without the gate (a fallback poll) still post nothing, because
    // PollOnce compares the per-toast hash. Repetition is suppressed at both levels.
    const PollResult r3 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r3.posts, 0);
    CHECK_EQ(postedCounter, 2);
}

POC_TEST("listener-snapshot", RepeatedCardIdentityUsesProductionRules)
{
    // The UI side of a repeat: the listener posts an update for the same toast, and
    // MergeOrIgnoreDuplicate must update the card instead of adding one. That method is private and
    // needs a real Surface, so its identity test is evaluated with the production helpers it calls:
    //   n.externalId && notification::HasExternalId(*it, n.externalId) && it->source == n.source
    Notice card;
    card.source = L"windows";
    card.externalId = 41;
    notification::AddExternalId(card, card.externalId);
    CHECK_MSG(notification::HasExternalId(card, 41), "a card knows its own listener id");
    CHECK_MSG(!notification::HasExternalId(card, 42), "and not another toast's id");

    Notice update;
    update.source = L"windows";
    update.externalId = 41;
    CHECK_MSG(update.externalId && notification::HasExternalId(card, update.externalId) && card.source == update.source,
              "an update for the same toast merges into the existing card (sameExternal)");
    update.source = L"wechat";
    CHECK_MSG(!(update.externalId && notification::HasExternalId(card, update.externalId) && card.source == update.source),
              "the same id from another source does not merge");

    // Two sender toasts, one card: it survives until every id is withdrawn.
    Notice second;
    second.source = L"windows";
    second.externalId = 42;
    notification::AddExternalId(card, second.externalId);
    CHECK_MSG(notification::HasExternalId(card, 42), "both toast ids belong to the one card");
    Notice w42;
    w42.source = L"windows";
    w42.externalId = 42;
    CHECK_MSG(!notification::WithdrawNotice(card, w42), "withdrawing one of two ids keeps the card");
    CHECK_MSG(notification::HasExternalId(card, 41), "the other id still belongs to the card");
    Notice w41;
    w41.source = L"windows";
    w41.externalId = 41;
    CHECK_MSG(notification::WithdrawNotice(card, w41), "withdrawing the last id removes the card");
}

POC_TEST("listener-snapshot", WithdrawalsOnDismissalAndAlwaysMode)
{
    StoreFixture fx(L"listener_withdraw");
    std::map<uint32_t, SeenToast> seen;
    bool first = true;
    int postedCounter = 0;
    Poll(fx.store.ReadAll(), seen, first, postedCounter); // baseline: the store is empty

    // Two toasts arrive and are posted.
    CHECK(fx.store.Insert({.id = 51, .text = L"posted A", .appId = L"S.Keeper", .app = L"Keeper"}));
    CHECK(fx.store.Insert({.id = 52, .text = L"posted B", .appId = L"S.Other", .app = L"Other"}));
    const PollResult r1 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r1.posts, 2);
    CHECK_EQ(postedCounter, 2);
    CHECK_MSG(seen[51].posted && seen[52].posted, "both are recorded as posted");
    CHECK_MSG(seen[51].appId == L"S.Keeper", "the posted entry carries the sender's app id");

    // Dismissed in the notification centre: both toasts leave, both cards are withdrawn.
    CHECK(fx.store.Exec("DELETE FROM Notification WHERE Id IN (51,52);"));
    const PollResult r2 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r2.withdrawals, 2);
    CHECK_MSG(r2.withdrawnIds == std::vector<uint32_t>({51, 52}), "withdrawals carry the listener ids, oldest first");
    CHECK_MSG(seen.empty(), "the seen map is empty again");

    // A toast that was only ever part of the baseline is never withdrawn: it never had a card.
    CHECK(fx.store.Insert({.id = 54, .text = L"already there", .appId = L"S.Keeper", .app = L"Keeper"}));
    std::map<uint32_t, SeenToast> restartedSeen;
    bool restartedFirst = true;
    int restartedPosts = 0;
    Poll(fx.store.ReadAll(), restartedSeen, restartedFirst, restartedPosts); // baseline: 54 recorded, not posted
    CHECK_EQ(restartedPosts, 0);
    CHECK(fx.store.Exec("DELETE FROM Notification WHERE Id = 54;"));
    const PollResult r3 = Poll(fx.store.ReadAll(), restartedSeen, restartedFirst, restartedPosts);
    CHECK_EQ(r3.withdrawals, 0);
    CHECK_MSG(r3.posts == 0, "and a first read after a restart posts nothing either");

    // notifyAlways: only a sender that was in front has its card withdrawn; a background sender's stays.
    std::map<uint32_t, SeenToast> alwaysSeen;
    bool alwaysFirst = true;
    int alwaysPosts = 0;
    CHECK(fx.store.Insert({.id = 61, .text = L"from Keeper", .appId = L"S.Keeper", .app = L"Keeper"}));
    CHECK(fx.store.Insert({.id = 62, .text = L"from Other", .appId = L"S.Other", .app = L"Other"}));
    const PollResult r4 = Poll(fx.store.ReadAll(), alwaysSeen, alwaysFirst, alwaysPosts); // baseline read: 61, 62 recorded
    CHECK_EQ(r4.posts, 0);
    CHECK(fx.store.Insert({.id = 63, .text = L"fresh from Keeper", .appId = L"S.Keeper", .app = L"Keeper"}));
    CHECK(fx.store.Insert({.id = 64, .text = L"fresh from Other", .appId = L"S.Other", .app = L"Other"}));
    const PollResult r5 = Poll(fx.store.ReadAll(), alwaysSeen, alwaysFirst, alwaysPosts);
    CHECK_EQ(r5.posts, 2);
    CHECK(fx.store.Exec("DELETE FROM Notification WHERE Id IN (63,64);"));
    const PollResult r6 = Poll(fx.store.ReadAll(), alwaysSeen, alwaysFirst, alwaysPosts, /*notifyAlways=*/true,
                               [](const SeenToast& t) { return t.appId == L"S.Keeper"; });
    CHECK_EQ(r6.withdrawals, 1);
    CHECK_MSG(r6.withdrawnIds == std::vector<uint32_t>({63}), "only the in-front sender's toast is withdrawn in always mode");
    CHECK_MSG(!alwaysSeen.contains(64), "the background toast still left the seen map (it will not be re-posted)");
}

POC_TEST("listener-snapshot", FilteredToastStillWithdraws)
{
    // Production order: the listener does not consult the user's settings. A QQ toast is recorded as
    // seen+posted here exactly like any other; only HandleNoticeMessage (source-filter tests) later
    // refuses to make it a card. When it is dismissed in the centre, DiffGoneToasts still emits a
    // withdrawal because SeenToast::posted is true. That withdrawal reaches the UI and finds no card.
    StoreFixture fx(L"listener_filtered");
    std::map<uint32_t, SeenToast> seen;
    bool first = true;
    int postedCounter = 0;
    Poll(fx.store.ReadAll(), seen, first, postedCounter); // baseline: empty store

    CHECK(fx.store.Insert({.id = 91, .text = L"from QQ", .appId = L"QQ.exe", .app = L"QQ"}));
    const PollResult r1 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r1.posts, 1);
    CHECK_MSG(seen.contains(91) && seen[91].posted, "the listener recorded the QQ toast as posted before any filtering");

    // HandleNoticeMessage would filter it here (source-filter/FilterGatesTheCardNotTheSeenEntry), so the
    // UI never had this card. Dismissing it in the centre still produces the withdrawal.
    CHECK(fx.store.Exec("DELETE FROM Notification WHERE Id = 91;"));
    const PollResult r2 = Poll(fx.store.ReadAll(), seen, first, postedCounter);
    CHECK_EQ(r2.withdrawals, 1);
    CHECK_MSG(r2.withdrawnIds == std::vector<uint32_t>({91}), "the filtered toast still yields a withdrawal for its listener id");
}

POC_TEST("listener-snapshot", DirectoryWatchSeesACommit)
{
    // A real ReadDirectoryChangesW on the synthetic store, filtered by the production
    // IsWpnDatabaseFile - the pair WpnDirWatcher uses (Reissue + BufferHasWpnDbChange).
    StoreFixture fx(L"listener_dirwatch");
    CHECK(fx.store.Insert({.id = 71, .text = L"initial", .appId = L"Poc.Sender", .app = L"Poc"}));
    CHECK(fx.store.Checkpoint());

    HANDLE dir = CreateFileW(fx.dir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    CHECK_MSG(dir != INVALID_HANDLE_VALUE, "the synthetic notifications directory can be watched");
    if (dir == INVALID_HANDLE_VALUE)
        return;

    // The change has to happen after the watch is issued; the synchronous call returns when it does.
    std::thread writer([&] {
        Sleep(150);
        fx.store.Insert({.id = 72, .text = L"arrived while watching", .appId = L"Poc.Sender", .app = L"Poc"});
        fx.store.Checkpoint();
    });
    BYTE buf[65536] = {};
    DWORD bytes = 0;
    constexpr DWORD kMask = FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_FILE_NAME;
    const BOOL watched = ReadDirectoryChangesW(dir, buf, DWORD(sizeof(buf)), FALSE, kMask, &bytes, nullptr, nullptr);
    writer.join();
    CHECK_MSG(watched != FALSE, "ReadDirectoryChangesW completed for the synthetic store");

    bool sawDbChange = false;
    size_t offset = 0;
    while (bytes >= offsetof(FILE_NOTIFY_INFORMATION, FileName) && offset + offsetof(FILE_NOTIFY_INFORMATION, FileName) <= bytes) {
        const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buf + offset);
        const size_t nameBytes = info->FileNameLength;
        if (nameBytes <= bytes - offset - offsetof(FILE_NOTIFY_INFORMATION, FileName) &&
            IsWpnDatabaseFile(std::wstring_view(info->FileName, nameBytes / sizeof(wchar_t))))
            sawDbChange = true;
        if (info->NextEntryOffset == 0 || info->NextEntryOffset > bytes - offset)
            break;
        offset += info->NextEntryOffset;
    }
    CloseHandle(dir);
    CHECK_MSG(sawDbChange, "the production file filter matches a real change notification for the store files");
}

POC_TEST("listener-snapshot", WaitDebounceAndBackoffMath)
{
    const ULONGLONG now = 1'000'000;
    CHECK_EQ(NextWpnWaitMs(now, /*watchActive=*/false, false, 0, now - 1000, false), DWORD(kWpnNoWatchPollMs - 1000));
    CHECK_EQ(NextWpnWaitMs(now, true, false, 0, now - 1000, false), DWORD(kWpnIdleFallbackMs - 1000));
    CHECK_EQ(NextWpnWaitMs(now, true, false, 0, now - 1000, true), DWORD(kWpnRecentFallbackMs - 1000));
    CHECK_EQ(NextWpnWaitMs(now, true, true, now + 150, now, false), DWORD(150));
    CHECK_EQ(NextWpnWaitMs(now + 200, true, true, now + 150, now, false), DWORD(0));

    CHECK_EQ(WpnChangeDeadline(now, 0, 0), now + kWpnDebounceMs);
    CHECK_EQ(WpnChangeDeadline(now, now + 1500, 0), now + 1500);
    CHECK_EQ(WpnChangeDeadline(now + 3000, now + 1500, 0), now + 3000 + kWpnDebounceMs);
    CHECK_EQ(WpnChangeDeadline(now, now + 1500, now + 250), now + 250);

    const ULONGLONG expected[] = {0, 1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (int i = 0; i < 9; ++i)
        CHECK_EQ(WpnFailureBackoffMs(i), expected[i]);
    CHECK_MSG(WpnFailureBackoffMs(100) == 60000, "the read backoff is capped at a minute");
    CHECK_MSG(ShouldLogWpnFailure(1) && ShouldLogWpnFailure(3), "the first three failures in a row are logged");
    CHECK_MSG(!ShouldLogWpnFailure(4), "then only every hundredth");
    CHECK_MSG(ShouldLogWpnFailure(100), "the hundredth is logged");
}

POC_TEST("listener-snapshot", DatabaseFileNameFilter)
{
    CHECK(IsWpnDatabaseFile(L"wpndatabase.db"));
    CHECK(IsWpnDatabaseFile(L"WPNDATABASE.DB"));
    CHECK(IsWpnDatabaseFile(L"wpndatabase.db-wal"));
    CHECK(IsWpnDatabaseFile(L"wpndatabase.db-journal"));
    CHECK(IsWpnDatabaseFile(L"C:\\Users\\x\\AppData\\Local\\Microsoft\\Windows\\Notifications\\wpndatabase.db-wal"));
    CHECK(IsWpnDatabaseFile(L"C:/Users/x/AppData/Local/Microsoft/Windows/Notifications/wpndatabase.db"));
    CHECK(!IsWpnDatabaseFile(L"wpndatabase.db-shm"));
    CHECK(!IsWpnDatabaseFile(L"other.db"));
    CHECK(!IsWpnDatabaseFile(L""));
    CHECK(!IsWpnDatabaseFile(L"wpndatabase.db.bak"));
}
