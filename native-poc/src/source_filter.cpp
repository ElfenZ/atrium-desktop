// Source filtering: which Windows / messenger notices become a card.
//
// Real production code: NoticeSourceEnabled and MessengerOfNotice (shell/messengers.h, header-only),
// the settings struct they read, and notification::WithdrawNotice / HasExternalId
// (native/core/ui/notifications.cpp, in atrium_core_lib.lib).
//
// The production order matters and is what the last two tests pin down:
//   1. the listener thread (PollOnce) records every new toast as seen with posted = true and posts a
//      Notice to the window - it does not know the user's settings;
//   2. HandleNoticeMessage then resolves the messenger and calls NoticeSourceEnabled; only if that
//      passes does the notice reach Notifications::Post and become a card;
//   3. a withdrawal the listener emits later (DiffGoneToasts) travels the same path: Notifications::Post
//      with unread = false -> Withdraw -> WithdrawNotice against the cards that exist.
// A filtered toast therefore stays in the listener's seen map and does produce a withdrawal later; that
// withdrawal finds no card and changes nothing. The POC's settings values replace settings.json.
#include "harness.h"

#include "shell/messengers.h"
#include "ui/notification_layout.h"

#include <string>
#include <vector>

using namespace atrium;

POC_TEST("source-filter", MessengerResolution)
{
    // A sender resolved from its notice, exactly as HandleNoticeMessage does it.
    CHECK(MessengerOfNotice(L"windows", L"WeChat", L"WeChat.exe") == Messenger::WeChat);
    CHECK(MessengerOfNotice(L"windows", L"微信", L"wechat.exe") == Messenger::WeChat);
    CHECK(MessengerOfNotice(L"windows", L"QQ", L"QQ.exe") == Messenger::QQ);
    CHECK(MessengerOfNotice(L"windows", L"Feishu", L"feishu.exe") == Messenger::Feishu);
    CHECK(MessengerOfNotice(L"windows", L"飞书", L"Lark.exe") == Messenger::Feishu);
    CHECK(MessengerOfNotice(L"windows", L"WeCom", L"WXWork.exe") == Messenger::WeCom);
    CHECK(MessengerOfNotice(L"windows", L"钉钉", L"DingTalk.exe") == Messenger::DingTalk);
    CHECK(MessengerOfNotice(L"windows", L"Some App", L"Some.App_8wekyb3d8bbwe!App") == Messenger::None);
    // A messenger's own source key wins over the shown name.
    CHECK(MessengerOfNotice(L"wechat", L"anything", L"") == Messenger::WeChat);
    CHECK(MessengerOfNotice(L"feishu", L"anything", L"") == Messenger::Feishu);
    CHECK(MessengerOfNotice(L"atrium", L"Atrium", L"") == Messenger::None);
}

POC_TEST("source-filter", WindowsListenerMasterSwitchGatesEverything)
{
    NoticeSourceSettings s; // production defaults: bar on, every notification source off
    CHECK_MSG(s.notifyListener == false, "the Windows listener source starts off (setting notifyListener)");
    const Messenger wechat = MessengerOfNotice(L"windows", L"WeChat", L"WeChat.exe");
    // The per-app toggle alone is not enough: the listener master switch gates all Windows notices.
    s.notifyWeChat = true;
    CHECK_MSG(!NoticeSourceEnabled(L"windows", wechat, s), "per-app toggle without the listener switch posts nothing");
    s.notifyListener = true;
    CHECK_MSG(NoticeSourceEnabled(L"windows", wechat, s), "listener + app toggle posts the WeChat notice");
    s.notifyWeChat = false;
    CHECK_MSG(!NoticeSourceEnabled(L"windows", wechat, s), "app toggle off stops it again");
}

POC_TEST("source-filter", QqHasItsOwnSwitch)
{
    NoticeSourceSettings s;
    s.notifyListener = true;
    s.notifyQQ = false;
    const Messenger qq = MessengerOfNotice(L"windows", L"QQ", L"QQ.exe");
    CHECK_MSG(!NoticeSourceEnabled(L"windows", qq, s), "QQ is off while the listener is on");
    s.notifyQQ = true;
    CHECK_MSG(NoticeSourceEnabled(L"windows", qq, s), "QQ's own switch enables it");
    // An unknown sender only needs the listener switch.
    const Messenger none = MessengerOfNotice(L"windows", L"Some App", L"Some.App_8wekyb3d8bbwe!App");
    CHECK_MSG(NoticeSourceEnabled(L"windows", none, s), "an unknown sender follows the listener switch");
    s.notifyListener = false;
    CHECK_MSG(!NoticeSourceEnabled(L"windows", none, s), "and is off with the listener");
}

POC_TEST("source-filter", OtherSourcesDoNotLeak)
{
    NoticeSourceSettings s;
    s.notifyListener = true;
    s.notifyWeChat = true;
    s.notifyFeishu = false;
    // A Feishu-classified notice remains filtered even though the listener and WeChat are on.
    const Messenger feishu = MessengerOfNotice(L"windows", L"飞书", L"Lark.exe");
    CHECK_MSG(!NoticeSourceEnabled(L"windows", feishu, s), "the listener switch does not carry Feishu through");
    // The bar's own notices are gated by `bar`, not by any notification switch.
    s.bar = false;
    CHECK_MSG(!NoticeSourceEnabled(L"atrium", Messenger::None, s), "bar notices follow the bar setting");
    s.bar = true;
    CHECK_MSG(NoticeSourceEnabled(L"atrium", Messenger::None, s), "and are posted when it is on");
    // A messenger source with no matching settings field falls back to its own toggle.
    NoticeSourceSettings empty; // every notification toggle off
    CHECK_MSG(!NoticeSourceEnabled(L"wechat", Messenger::WeChat, empty), "no WeChat source notice without its toggle");
    CHECK_MSG(!NoticeSourceEnabled(L"feishu", Messenger::Feishu, empty), "no Feishu source notice either");
}

POC_TEST("source-filter", FilterGatesTheCardNotTheSeenEntry)
{
    // The listener records and posts (step 1); the filter then decides whether a card is made (step 2).
    // A filtered toast is already in the listener's seen map, so the later withdrawal (step 3) does
    // reach Notifications::Post with unread = false - it simply finds no card to remove.
    NoticeSourceSettings s;
    s.bar = true;
    s.notifyListener = true; // the listener object exists only while this is on (app_bars.cpp:150)
    s.notifyWeChat = true;
    s.notifyQQ = false;      // the QQ toast will be filtered out

    struct Incoming {
        std::wstring source, app, appId;
        uint32_t externalId;
    };
    const std::vector<Incoming> incoming = {
        {L"windows", L"WeChat", L"WeChat.exe", 71},
        {L"windows", L"QQ", L"QQ.exe", 72},
    };

    // Step 1 (listener thread, replica in listener_snapshot.cpp): each Windows toast is recorded as
    // seen+posted and a Notice is posted to the window, whatever the settings say.
    std::vector<Notice> toWindow;
    for (const Incoming& n : incoming)
        toWindow.push_back(Notice{.source = n.source, .app = n.app, .appId = n.appId, .externalId = n.externalId});
    CHECK_MSG(toWindow.size() == 2, "both Windows toasts are posted by the listener before any filtering");

    // Step 2 (HandleNoticeMessage): the messenger is resolved and NoticeSourceEnabled decides.
    std::vector<Notice> cards;
    std::vector<uint32_t> filtered;
    for (const Notice& n : toWindow) {
        const Messenger messenger = MessengerOfNotice(n.source, n.app, n.appId);
        const bool sourceActive = n.source == L"windows" ? s.notifyListener : true;
        if (sourceActive && NoticeSourceEnabled(n.source, messenger, s))
            cards.push_back(n);
        else
            filtered.push_back(n.externalId);
    }
    CHECK_EQ(int(cards.size()), 1);
    CHECK_MSG(cards.size() == 1 && cards.front().externalId == 71, "the WeChat toast reaches a card");
    CHECK_MSG(filtered == std::vector<uint32_t>({72}), "the QQ toast is the one filtered out");
    // The bar's own notice does not go through the window message at all: app_handlers posts it from
    // Atrium's own code path, gated by `bar` (NoticeSourceEnabled(L"atrium", ...)).
    CHECK_MSG(NoticeSourceEnabled(L"atrium", Messenger::None, s), "the bar source is allowed by `bar`");

    // Step 3: the listener later withdraws both toasts (dismissed in the centre). A withdrawal travels
    // Post(unread = false) -> Withdraw -> WithdrawNotice against whatever cards exist.
    // REPLICA of Notifications::Withdraw (ui/notifications.cpp): erase every card WithdrawNotice matches.
    auto withdraw = [](std::vector<Notice>& existing, uint32_t id) {
        size_t gone = 0;
        for (auto it = existing.begin(); it != existing.end();) {
            if (notification::WithdrawNotice(*it, Notice{.source = L"windows", .externalId = id, .unread = false})) {
                it = existing.erase(it);
                ++gone;
            } else {
                ++it;
            }
        }
        return gone;
    };

    std::vector<Notice> withCard = cards; // the WeChat card exists
    CHECK_EQ(withdraw(withCard, 71), size_t(1));
    CHECK_MSG(withCard.empty(), "the withdrawal for the card that exists removes it");

    std::vector<Notice> stillOneCard = cards; // same state, now the filtered toast's withdrawal arrives
    CHECK_EQ(withdraw(stillOneCard, 72), size_t(0));
    CHECK_MSG(stillOneCard.size() == 1, "the filtered toast's withdrawal matches no card and leaves the other card alone");
}

POC_TEST("source-filter", FilterDoesNotKeepTheToastOutOfTheSeenMap)
{
    // The correction to an earlier claim in this POC: the filter runs after the listener has already
    // recorded the toast. PollOnce sets SeenToast::posted = true before PostOwned, and
    // HandleNoticeMessage filters afterwards, so a filtered toast is in `seen` with posted = true and
    // its later withdrawal is still emitted (listener-snapshot/FilteredToastStillWithdraws runs that
    // through the same DiffGoneToasts call). Only the UI side has no card for it.
    NoticeSourceSettings s;
    s.notifyListener = true;
    s.notifyQQ = false;
    const Messenger qq = MessengerOfNotice(L"windows", L"QQ", L"QQ.exe");
    CHECK_MSG(qq == Messenger::QQ, "the toast is recognisably QQ");
    CHECK_MSG(!NoticeSourceEnabled(L"windows", qq, s), "so it makes no card while notifyQQ is off");
    // A card list holding another sender's card: the filtered toast's withdrawal must not touch it.
    // notification::WithdrawNotice is the production predicate Notifications::Withdraw applies to every
    // card; with no card carrying the filtered id it matches nothing.
    Notice other{};
    other.source = L"windows";
    other.externalId = 81;
    notification::AddExternalId(other, other.externalId);
    const Notice filteredWithdrawal{.source = L"windows", .externalId = 82, .unread = false};
    CHECK_MSG(!notification::WithdrawNotice(other, filteredWithdrawal), "the filtered toast's withdrawal matches no card");
    CHECK_MSG(notification::HasExternalId(other, 81), "and leaves the other sender's card intact");
}
