#include "settings.h"
#include <winrt/base.h>
#include "shell/tray_model.h"
#include "ui/tray_tooltip.h"

#include <cassert>
#include <iostream>

using namespace atrium;

namespace {

void GuidSurvivesRestartAndDoesNotFallBackByApp()
{
    const auto guid = tray::NormalizeTrayGuid(L"{6DA68F06-00F1-4E6E-8158-7F1FFD4F9DB9}");
    assert((guid) == (L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}"));
    assert(tray::NormalizeTrayGuid(L"{00000000-0000-0000-0000-000000000000}").empty());

    TrayIcon hosted, explorer, other;
    hosted.hostKey = L"guid:" + guid;
    hosted.pid = 42;
    explorer.recordId = L"guid:" + guid;
    explorer.shell = {11, 22, 33};
    explorer.packageFamily = other.packageFamily = L"example_publisher";
    other.hostKey = L"hwnd:100:1";
    other.pid = 43;
    const tray_detail::TrayPinIdentity pin{guid, {}, L"example_publisher"};
    std::vector<TrayIcon> before{hosted, other}, after{other, explorer};
    assert((tray_detail::SelectTrayPin(before, pin)) == (&before[0]));
    assert((tray_detail::SelectTrayPin(after, pin)) == (&after[1]));
    assert((tray_detail::SelectTrayPin({other}, pin)) == (nullptr));
    assert((tray_detail::SelectTrayPin({hosted, explorer}, pin)) == (nullptr));
    explorer.weakTrayPinTarget = true;
    assert((tray_detail::SelectTrayPin({explorer}, pin)) == (nullptr));
}

void UniqueApplicationBindingRejectsMultipleRegistrations()
{
    TrayIcon first, second;
    first.packageFamily = second.packageFamily = L"example_publisher";
    first.hostKey = L"hwnd:100:1";
    first.pid = 42;
    second.hostKey = L"hwnd:200:1";
    // An unclickable second icon is still identity evidence; it must not break the tie.
    const tray_detail::TrayPinIdentity pin{{}, {}, L"example_publisher"};
    const std::vector<TrayIcon> unique{first};
    assert((tray_detail::SelectTrayPin(unique, pin)) == (&unique[0]));
    assert((tray_detail::SelectTrayPin({first, second}, pin)) == (nullptr));
    first.trustedIdentity = false;
    assert((tray_detail::SelectTrayPin({first}, pin)) == (nullptr));
}

void BrowserShortcutsCannotInheritTrayIdentityOrSavedGuid()
{
    detail::TaskPin browser;
    browser.aumid = L"Browser_example!App";
    browser.arguments = L"--start-minimized";
    assert(tray_detail::ResolveTrayPinIdentity(browser));
    for (const wchar_t* args : {L"--APP-ID=site", L"\"--app\" https://example.test", L"--profile-directory Profile", L"--user-data-dir=Other", L"-P profile"}) {
        auto app = browser;
        app.arguments = args; // also covers arguments read from a shortcut
        assert(!(tray_detail::ResolveTrayPinIdentity(app)));
    }
    browser.app.args = L"--app-id=site";
    browser.app.trayGuid = L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    assert(!(tray_detail::ResolveTrayPinIdentity(browser)));
    browser.app.args.clear();
    browser.installedWebApp = true; // _crx_ AUMID, even without explicit arguments
    assert(!(tray_detail::ResolveTrayPinIdentity(browser)));
}

void OpenDockOverflowTracksRegistrationAndWidthWithoutFilteringTop()
{
    const tray::TargetKey oldRegistration{{11, 22, 33}, {1}, L"guid:A", L"app.exe", L"Old"};
    const tray::TargetKey newRegistration{{44, 55, 66}, {2}, L"guid:A", L"app.exe", L"New"};
    tray::DockOverflowSlots dock{1, {oldRegistration}};
    tray::DockOverflowSlots top;
    assert(dock.Hides(oldRegistration));
    assert(!(dock.Hides(newRegistration)));
    assert(!(dock.Update(2, {newRegistration})));
    assert(dock.Update(1, {newRegistration}));
    assert(!(dock.Hides(oldRegistration)));
    assert(dock.Hides(newRegistration));
    assert(dock.Update(1, {})); // the bar narrowed and ran out of resident slots
    assert(!(dock.Hides(newRegistration)));
    assert(!(top.Update(1, {newRegistration})));
    assert(!(top.Hides(newRegistration)));
}

void PrivacySuppressesAccountTipAndExecutableFallback()
{
    const std::wstring tip = L"Synthetic account\nUnread";
    assert(TrayPinTooltip(true, tip, L"C:\\Example\\app.exe").empty());
    assert(TrayPinTooltip(true, {}, L"C:\\Example\\app.exe").empty());
    assert((TrayPinTooltip(false, tip, {})) == (L"Synthetic account"));
    assert((TrayPinTooltip(false, {}, L"C:\\Example\\app.exe")) == (L"app.exe"));
}

void SpaceOnlyAllowsWholeSlots()
{
    assert((tray::FitTrayPins(4, 35, 32, 4)) == (0));
    assert((tray::FitTrayPins(4, 72, 32, 4)) == (2));
    assert((tray::FitTrayPins(4, 108, 48, 6)) == (2)); // 150% scale
    assert((tray::FitTrayPins(1, 180, 32, 4)) == (1));
}

void GuidPinRequiresTheSameExplorerRegistrationAfterNotSent()
{
    TrayIcon icon;
    icon.hostKey = L"guid:{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    icon.exe = L"C:\\Example\\app.exe";
    const tray::ShellSession shell{11, 22, 33};
    const tray::TargetKey other{shell, {1}, L"guid:{fda68f06-00f1-4e6e-8158-7f1ffd4f9db9}", icon.exe, L"Other account"};
    for (const auto [hosted, explorer] : {std::pair{tray::HostAction::Left, tray::Action::Left}, std::pair{tray::HostAction::Right, tray::Action::Right},
                                         std::pair{tray::HostAction::Double, tray::Action::Double},
                                         std::pair{tray::HostAction::DoubleContinuation, tray::Action::DoubleContinuation}}) {
        icon.explorerTarget.reset();
        icon.strictPinnedClick = false;
        assert((tray_detail::HostedClickFallback(icon, hosted)) == (explorer)); // normal item preserves the program fallback
        icon.strictPinnedClick = true;
        assert(!(tray_detail::HostedClickFallback(icon, hosted)));
        icon.explorerTarget = other;
        assert(!(tray_detail::HostedClickFallback(icon, hosted)));
        icon.explorerTarget->identity.clear(); // runtime evidence alone cannot prove the saved GUID
        assert(!(tray_detail::HostedClickFallback(icon, hosted)));
        icon.explorerTarget->identity = icon.hostKey;
        assert((tray_detail::HostedClickFallback(icon, hosted)) == (explorer));
    }
    assert((tray::ResolveTarget(icon.ActionTarget(), shell, {other}).reason) == (tray::Resolution::Conflict));
    assert((tray::ResolveTarget(icon.ActionTarget(), shell, {other, *icon.explorerTarget}).reason) == (tray::Resolution::Ambiguous));
    assert((tray::ResolveTarget(icon.ActionTarget(), shell, {*icon.explorerTarget}).index) == (0u));
}

void PinWithoutGuidAlsoRequiresTheSameRegistrationAfterNotSent()
{
    TrayIcon icon;
    icon.hostKey = L"hwnd:1000:1"; // host stores HWND in hex, Explorer stores it in decimal
    icon.pid = 42;
    icon.exe = L"C:\\Example\\app.exe";
    const tray::ShellSession shell{11, 22, 33};
    const tray::TargetKey other{shell, {1}, L"uid:42:8192:1", icon.exe, L"Other registration"};
    const tray::TargetKey selected{shell, {1}, L"uid:42:4096:1", icon.exe, L"Selected registration"};
    for (const auto [hosted, explorer] : {std::pair{tray::HostAction::Left, tray::Action::Left}, std::pair{tray::HostAction::Right, tray::Action::Right},
                                         std::pair{tray::HostAction::Double, tray::Action::Double},
                                         std::pair{tray::HostAction::DoubleContinuation, tray::Action::DoubleContinuation}}) {
        icon.explorerTarget.reset();
        icon.strictPinnedClick = false;
        assert((tray_detail::HostedClickFallback(icon, hosted)) == (explorer));
        icon.strictPinnedClick = true;
        assert(!(tray_detail::HostedClickFallback(icon, hosted)));
        icon.explorerTarget = other; // same EXE, PID and UID, but different HWND
        assert(!(tray_detail::HostedClickFallback(icon, hosted)));
        icon.explorerTarget = selected;
        assert((tray_detail::HostedClickFallback(icon, hosted)) == (explorer));
    }
    assert((tray::ResolveTarget(icon.ActionTarget(), shell, {other}).reason) == (tray::Resolution::Conflict));
    assert((tray::ResolveTarget(icon.ActionTarget(), shell, {selected}).index) == (0u));
}

void PresentMalformedGuidDoesNotDowngradeToAProgramPin()
{
    Settings parsed;
    assert(Settings::FromJson(LR"({"trayPins":[{"path":"a.exe","trayGuid":null},{"path":"b.exe","trayGuid":12},
        {"path":"c.exe","trayGuid":""},{"path":"d.exe","trayGuid":"invalid"},{"path":"upper.exe","trayGuid":"{6DA68F06-00F1-4E6E-8158-7F1FFD4F9DB9}"},
        {"path":"plus.exe","trayGuid":"{6da68f06-+0f1-4e6e-8158-7f1ffd4f9db9}"},
        {"path":"valid.exe","trayGuid":"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}"},{"path":"legacy.exe"}]})", Settings{}, parsed));
    assert((parsed.trayPins.size()) == (2u));
    assert((parsed.trayPins[0].path) == (L"valid.exe"));
    assert((parsed.trayPins[0].trayGuid) == (L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}"));
    assert((parsed.trayPins[1].path) == (L"legacy.exe"));
    assert(parsed.trayPins[1].trayGuid.empty());
}


} // namespace

int main() {
    winrt::init_apartment();
    GuidPinRequiresTheSameExplorerRegistrationAfterNotSent();
    PinWithoutGuidAlsoRequiresTheSameRegistrationAfterNotSent();
    PresentMalformedGuidDoesNotDowngradeToAProgramPin();
    GuidSurvivesRestartAndDoesNotFallBackByApp();
    UniqueApplicationBindingRejectsMultipleRegistrations();
    BrowserShortcutsCannotInheritTrayIdentityOrSavedGuid();
    OpenDockOverflowTracksRegistrationAndWidthWithoutFilteringTop();
    PrivacySuppressesAccountTipAndExecutableFallback();
    SpaceOnlyAllowsWholeSlots();
    std::cout << "9 offline tray regression cases passed" << std::endl;
}
