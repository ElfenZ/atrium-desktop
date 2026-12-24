// Proof shared by the visible badge publisher and the notification center.
#pragma once

#include "notice.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

namespace atrium {

class TaskModel;
struct TaskItem;
struct TrayIcon;

std::wstring MatchNoticeExactBadgeTask(const std::vector<TaskItem>& tasks, const TaskModel& model, const Notice& notice);
const TrayIcon* MatchNoticeExactBadgeTray(const std::vector<TrayIcon>& icons, const Notice& notice);

struct VisibleNoticeBadge {
    int count = 0;          // actual positive number passed to the painter
    std::wstring taskKey;   // exact key whose generic Windows count was included
    std::wstring trayKey;   // exact registration whose generic Windows count was included
    std::vector<DWORD> wechatPids; // reader-backed positive contributions included in this badge
};

struct NoticeBadgeCoverage {
    std::set<uint64_t> windows, wechat;
    bool operator==(const NoticeBadgeCoverage&) const = default;
};

inline int64_t NoticeSourceCreated(const Notice& n) { return n.sourceCreated ? n.sourceCreated : n.toastCreated; }

inline bool CoveredByVisibleBadge(const Notice& notice, const NoticeBadgeCoverage& visible)
{
    return notice.unread && !notice.flashFallback && notice.count > 0 && notice.coverage.size() == static_cast<size_t>(notice.count) &&
           std::ranges::all_of(notice.coverage, [&](const auto& part) {
               return (part.badgeCredit && visible.windows.contains(part.badgeCredit)) ||
                      (part.wechatBadgeCredit && visible.wechat.contains(part.wechatBadgeCredit));
           });
}

inline bool SameNoticeSourceItem(const Notice& existing, const Notice& incoming)
{
    if (!incoming.externalId || incoming.source != existing.source || (!incoming.appId.empty() && incoming.appId != existing.appId))
        return false;
    const auto created = NoticeSourceCreated(incoming);
    if (!existing.coverage.empty())
        return std::ranges::any_of(existing.coverage, [&](const auto& part) {
            return part.externalId == incoming.externalId && (!created || !part.toastCreated || created == part.toastCreated);
        });
    const auto previous = NoticeSourceCreated(existing);
    return (!created || !previous || created == previous) &&
           (existing.externalId == incoming.externalId || std::ranges::find(existing.externalIds, incoming.externalId) != existing.externalIds.end());
}

inline bool CanMergeNoticeConversations(const Notice& existing, const Notice& incoming)
{
    if (existing.source != L"wechat" || incoming.source != L"wechat")
        return true;
    if (existing.flashFallback || incoming.flashFallback)
        return existing.flashFallback && incoming.flashFallback && existing.pid == incoming.pid;
    return existing.pid && existing.pid == incoming.pid && existing.wechatInstance && existing.wechatInstance == incoming.wechatInstance &&
           !existing.conversationKey.empty() && existing.conversationKey == incoming.conversationKey;
}

inline void EnsureNoticeCoverage(Notice& notice)
{
    if (!notice.coverage.empty())
        return;
    if (notice.count == 1 && notice.externalIds.size() <= 1 && notice.badgeCredits.size() <= 1) {
        NoticeCoveragePart part{notice.externalId, NoticeSourceCreated(notice), notice.badgeCredits.empty() ? 0 : notice.badgeCredits.front(),
                                notice.wechatBadgeCredit};
        if (notice.externalId) {
            part.title = notice.title;
            part.body = notice.body;
            part.action = notice.action;
        }
        notice.coverage.push_back(std::move(part));
        return;
    }
    if (notice.externalId && std::ranges::find(notice.externalIds, notice.externalId) == notice.externalIds.end())
        notice.coverage.push_back({notice.externalId, NoticeSourceCreated(notice)});
    for (const auto id : notice.externalIds)
        notice.coverage.push_back({id});
    while (notice.coverage.size() < static_cast<size_t>(std::max(1, notice.count)))
        notice.coverage.emplace_back();
}

inline void MergeNoticeCoverage(Notice& merged, const Notice& incoming, bool sameExternal)
{
    EnsureNoticeCoverage(merged);
    if (!merged.unread)
        for (auto& part : merged.coverage)
            part.badgeCredit = part.wechatBadgeCredit = 0;
    if (!sameExternal) {
        merged.coverage.insert(merged.coverage.end(), incoming.coverage.begin(), incoming.coverage.end());
        return;
    }
    const auto created = NoticeSourceCreated(incoming);
    const auto part = std::ranges::find_if(merged.coverage, [&](const auto& member) {
        return member.externalId == incoming.externalId && (!member.toastCreated || !created || member.toastCreated == created);
    });
    if (part != merged.coverage.end()) {
        part->toastCreated = created ? created : part->toastCreated;
        if (!part->badgeCredit && !incoming.coverage.empty())
            part->badgeCredit = incoming.coverage.front().badgeCredit;
        part->title = incoming.title;
        part->body = incoming.body;
        part->action = incoming.action;
        std::rotate(part, std::next(part), merged.coverage.end());
    }
}

// A source withdrawal changes the inbox, not the visible center's read state.
// Return true when the whole card is gone. For a partial withdrawal, report
// only the retired Windows credits so the remaining card keeps its own credits.
inline bool WithdrawNoticeCoverage(Notice& existing, const Notice& withdrawal, std::vector<uint64_t>& withdrawnCredits)
{
    if (existing.source != withdrawal.source)
        return false;
    if (existing.source == L"wechat") {
        if (withdrawal.flashFallback)
            return existing.flashFallback && withdrawal.pid && existing.pid == withdrawal.pid;
        return withdrawal.pid && existing.pid == withdrawal.pid && withdrawal.wechatInstance && existing.wechatInstance == withdrawal.wechatInstance &&
               !withdrawal.conversationKey.empty() && existing.conversationKey == withdrawal.conversationKey &&
               (withdrawal.conversationName.empty() || existing.conversationName == withdrawal.conversationName);
    }
    if (!withdrawal.externalId)
        return existing.title == withdrawal.title && (!withdrawal.pid || existing.pid == withdrawal.pid);
    if (!withdrawal.appId.empty() && existing.appId != withdrawal.appId)
        return false;
    EnsureNoticeCoverage(existing);
    const auto created = NoticeSourceCreated(withdrawal);
    const bool latestWithdrawn = !existing.coverage.empty() && existing.coverage.back().externalId == withdrawal.externalId &&
                                 (!created || existing.coverage.back().toastCreated == created);
    std::erase_if(existing.coverage, [&](const auto& part) {
        if (part.externalId != withdrawal.externalId || (created && part.toastCreated != created))
            return false;
        if (part.badgeCredit) {
            withdrawnCredits.push_back(part.badgeCredit);
            std::erase(existing.badgeCredits, part.badgeCredit);
        }
        return true;
    });
    if (std::ranges::any_of(existing.coverage, [&](const auto& part) { return part.externalId == withdrawal.externalId; }))
        return false;
    std::erase(existing.externalIds, withdrawal.externalId);
    if (existing.externalId == withdrawal.externalId)
        existing.externalId = existing.externalIds.empty() ? 0 : existing.externalIds.front();
    if (!existing.coverage.empty()) {
        existing.count = int(existing.coverage.size());
        if (latestWithdrawn) {
            const auto& latest = existing.coverage.back();
            if (!latest.title.empty())
                existing.title = latest.title;
            existing.body = latest.body;
            existing.action = latest.action;
        }
    }
    return existing.coverage.empty();
}

} // namespace atrium
