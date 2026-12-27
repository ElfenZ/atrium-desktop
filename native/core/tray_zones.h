// Resolve the Dock tray regions from a single live snapshot and edit their saved order.
#pragma once

#include "settings.h"
#include "shell/tray_model.h"
#include "shell/tray_pin_identity.h"

#include <array>

namespace atrium::tray {

enum class Zone { Resident, Hidden, Second };

inline const wchar_t* ZoneName(Zone zone)
{
    switch (zone) {
    case Zone::Resident: return L"resident";
    case Zone::Second: return L"second";
    default: return L"hidden";
    }
}

struct Zones {
    std::vector<const TrayIcon*> resident, hidden, second;
};

inline const TrayIcon* ResolveZonePin(const std::vector<TrayIcon>& icons, const PinnedApp& pin, DWORD ownPid)
{
    return tray_detail::SelectTrayPin(icons, tray_detail::ResolveTrayPinIdentity(detail::ResolveTaskPin(pin)), ownPid);
}

inline Zones ResolveZones(const Settings& settings, const std::vector<TrayIcon>& icons, DWORD ownPid, bool allowSecond = true)
{
    Zones zones;
    std::vector<bool> assigned(icons.size());
    const auto claim = [&](const auto& pins, auto& into, size_t slots) {
        for (const auto& pin : pins) {
            if (into.size() == slots)
                break;
            if (const auto* icon = ResolveZonePin(icons, pin, ownPid)) {
                const size_t index = size_t(icon - icons.data());
                if (!assigned[index]) {
                    into.push_back(icon);
                    assigned[index] = true;
                }
            }
        }
    };
    if (allowSecond && settings.secondTray)
        claim(settings.secondTrayPins, zones.second, Settings::kMaxTrayPins);
    claim(settings.trayPins, zones.resident, Settings::kMaxTrayPins);
    claim(settings.trayHiddenOrder, zones.hidden, SIZE_MAX);
    for (size_t i = 0; i < icons.size(); ++i)
        if (!assigned[i])
            zones.hidden.push_back(&icons[i]);
    return zones;
}

// `source` and `before` are gesture snapshots, not references into `icons`. A freshly
// started instance can match the saved pin but is not the registration being dragged.
inline bool MoveIcon(Settings& settings, const std::vector<TrayIcon>& icons, const TrayIcon& source, Zone to, const TrayIcon* before, DWORD ownPid)
{
    const auto findLive = [&](const TrayIcon& original) -> const TrayIcon* {
        const auto match = tray_detail::UniqueTrayMatch(icons, [&](const TrayIcon& now) { return SameTrayRegistration(original, now); });
        return match ? &icons[*match] : nullptr;
    };
    const auto* icon = findLive(source);
    if (!icon)
        return false;
    const auto isSource = [&](const PinnedApp& saved) { return ResolveZonePin(icons, saved, ownPid) == icon; };
    auto pin = tray_detail::TrayPinForIcon(icons, *icon, ownPid);
    // Some package registrations expose no executable or GUID. A previously saved
    // AUMID can still uniquely resolve them and can move between the regions.
    for (const auto* group : {&settings.trayPins, &settings.secondTrayPins, &settings.trayHiddenOrder}) {
        if (pin)
            break;
        if (const auto alias = std::ranges::find_if(*group, isSource); alias != group->end())
            pin = *alias;
    }
    if (!pin)
        return false;
    const auto* anchor = before ? findLive(*before) : nullptr;
    if (before && (!anchor || anchor == icon))
        return false;

    auto resident = settings.trayPins;
    auto hidden = settings.trayHiddenOrder;
    auto second = settings.secondTrayPins;
    auto& destination = to == Zone::Resident ? resident : to == Zone::Second ? second : hidden;
    // Materialize the editable part of the hidden panel before inserting into it.
    // Already saved and offline records are left exactly where the user put them.
    if (to == Zone::Hidden) {
        for (const auto* entry : ResolveZones(settings, icons, ownPid).hidden) {
            if (std::ranges::any_of(hidden, [&](const PinnedApp& saved) { return ResolveZonePin(icons, saved, ownPid) == entry; }))
                continue;
            if (auto ordered = tray_detail::TrayPinForIcon(icons, *entry, ownPid))
                hidden.push_back(std::move(*ordered));
        }
    }

    for (auto* list : std::array{&resident, &hidden, &second})
        std::erase_if(*list, isSource);
    if (to != Zone::Hidden && destination.size() >= Settings::kMaxTrayPins)
        return false;

    auto insert = destination.end();
    if (anchor) {
        insert = std::ranges::find_if(destination, [&](const PinnedApp& saved) { return ResolveZonePin(icons, saved, ownPid) == anchor; });
        if (insert == destination.end())
            return false;
    }
    destination.insert(insert, *pin);
    settings.trayPins = std::move(resident);
    settings.trayHiddenOrder = std::move(hidden);
    settings.secondTrayPins = std::move(second);
    return true;
}

} // namespace atrium::tray
