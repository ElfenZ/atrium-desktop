// Sidebar (DESIGN.md §17): a single glass sheet along one screen edge holding clipboard history,
// recently opened files and a temporary shelf. Reveals from the outer screen edge or by shortcut,
// with per-section scrolling, collapsible headers and draggable splitters.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "shell/clipboard_history.h"
#include "shell/displays.h"
#include "shell/recent_files.h"
#include "ui/kit.h"
#include "ui/sidebar_model.h"
#include "ui/surface.h"

#include <windows.h>

#include <array>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace atrium {

class Sidebar {
public:
    enum class RevealMode { Shortcut, Edge };

    explicit Sidebar(HINSTANCE instance);
    ~Sidebar();
    Sidebar(const Sidebar&) = delete;
    Sidebar& operator=(const Sidebar&) = delete;

    void Configure(bool enabled, bool onLeft, bool showClipboard, bool showRecent, bool showShelf, bool remoteVisible, float radius);
    void Open(RECT work, HWND previous, RevealMode mode);
    void Toggle(RECT work, HWND previous);
    void Close(bool animate = true);
    bool Visible() const { return surface_.Visible() && !retracting_; }

    // Called when edge hover triggers reveal so ExtrasHost can dismiss other popups first.
    std::function<void(RECT work)> onEdgeSummon;

private:
    static constexpr UINT_PTR kEdgePollTimer = 0x5401;
    static constexpr UINT_PTR kLeaveCheckTimer = 0x5402;
    static constexpr UINT_PTR kScrollFadeTimer = 0x5403;
    static constexpr UINT_PTR kPasteSendTimer = 0x5404;
    static constexpr UINT_PTR kFinishCloseTimer = 0x5405;
    static constexpr UINT kOutsideClickMsg = WM_APP + 0x61;
    static constexpr UINT kClipboardReadyMsg = WM_APP + 0x62;
    static constexpr UINT kClipboardPasteMsg = WM_APP + 0x63;
    static constexpr UINT kRecentReadyMsg = WM_APP + 0x64;
    static constexpr UINT kIconReadyMsg = WM_APP + 0x65;

    static constexpr double kOpenMs = 280.0;
    static constexpr double kCloseMs = 200.0;
    static constexpr float kSlideDip = 48.f;
    static constexpr ULONGLONG kEdgeSummonMs = 250;
    static constexpr ULONGLONG kEdgeDismissMs = 400;
    static constexpr float kScrollWheelStep = 96.f;
    static constexpr float kScrollTrackPad = 4.f;
    static constexpr float kScrollMinThumb = 28.f;

    struct ClipCard {
        size_t itemIndex = 0;
        float y = 0, h = 0;
        float contentH = 0;
        float imgW = 0, imgH = 0;
        std::wstring metaText;
        std::wstring fileTitle, fileFolder;
    };

    struct RecentRow {
        bool header = false;
        std::wstring title, subtitle, path;
        float y = 0, h = 0;
    };

    struct IconJob {
        std::wstring path;
        int px = 0;
    };
    struct IconRead {
        std::wstring path;
        int px = 0;
        IconImage image;
    };
    struct CachedIcon {
        IconImage image;
        int px = 0;
    };

    // Painting (sidebar_paint.cpp).
    void Paint(Canvas& c);
    void PaintSectionHeader(Canvas& c, const Theme& t, sidebar::Section sec);
    void PaintClipboardBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body);
    void PaintClipboardCard(Canvas& c, const Theme& t, size_t idx, const ClipCard& card, float y);
    void PaintRecentBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body);
    void PaintRecentRow(Canvas& c, const Theme& t, size_t idx, const RecentRow& row, float y);
    void PaintShelfBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body);
    void PaintSplitters(Canvas& c, const Theme& t);
    void PaintScrollbar(Canvas& c, const Theme& t, size_t secIdx, const D2D1_RECT_F& body);
    void PaintFileIcon(Canvas& c, const Theme& t, const std::wstring& path, D2D1_RECT_F at);
    void BeginSectionScrollFade(Canvas& c, const D2D1_RECT_F& body, size_t secIdx, bool& faded) const;

    // Input (sidebar_input.cpp).
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool OnTimer(WPARAM id);
    void OnMouseMove(POINT pt);
    void OnMouseDown(POINT pt);
    void OnMouseUp();
    void OnMouseWheel(POINT screenPt, short delta);
    bool OnSetCursor(LPARAM l);
    void OnOutsideMouseDown(POINT screen);
    void ClearHover();

    // Hit testing (sidebar_input.cpp).
    int HeaderActionAt(D2D1_POINT_2F p) const;
    int HeaderAt(D2D1_POINT_2F p) const;
    int SplitterAt(D2D1_POINT_2F p) const;
    int ScrollbarAt(D2D1_POINT_2F p) const;
    int SectionBodyAt(D2D1_POINT_2F p) const;
    int ClipCardAt(D2D1_POINT_2F p, bool& onDelete) const;
    int RecentRowAt(D2D1_POINT_2F p, bool& onReveal) const;
    static D2D1_RECT_F DeleteButtonRect(const D2D1_RECT_F& cardRect);
    static D2D1_RECT_F RevealButtonRect(float rowTop, float right);

    // State, layout and workers (sidebar.cpp).
    void UpdateLayout();
    void RebuildClipboardMetrics();
    void RebuildRecentRows();
    void RefreshMetaTimes();
    void PublishGlass(float slideX, float alpha, bool animating);
    void FinishClose();
    void PollEdgeSummon();
    void PollEdgeLeave();
    void SendPasteKeystroke();
    float MaxScroll(size_t secIdx) const;
    bool ScrollbarThumbRect(size_t secIdx, float& trackTop, float& trackBottom, float& thumbTop, float& thumbH) const;
    void NoteScrollActivity(size_t secIdx, double durationMs = 950.0);
    void DragScrollTo(size_t secIdx, float dipY);
    void ShellWorker(HWND ui);
    void RequestRecentRefresh();
    void WantIcon(const std::wstring& path);
    void QueueReveal(std::wstring path);
    void OnIconsReady();
    void OnClipboardSnapshot(std::unique_ptr<clipboard::Snapshot> snap);
    void OnRecentSnapshot(std::unique_ptr<std::vector<recent::Entry>> entries);

    Surface surface_;
    bool enabled_ = false;
    bool onLeft_ = false;
    bool remoteVisible_ = false;
    float radius_ = sidebar::kRadius;
    sidebar::SectionConfig config_;
    sidebar::Layout layout_;

    float w_ = sidebar::kWidth, h_ = 640.f, winW_ = sidebar::kWidth + sidebar::kEdgeMargin, panelLeft_ = 0.f;
    RevealMode mode_ = RevealMode::Shortcut;
    HWND previous_ = nullptr;
    HWND pasteTarget_ = nullptr;
    bool retracting_ = false;
    float animStart_ = 0.f, animValue_ = 0.f;
    double animStartMs_ = 0.0, lastPaint_ = 0.0;
    int mouseWatcherToken_ = 0;

    // Edge summon / dismiss state.
    EdgeDwellState edgeDwell_;
    HMONITOR edgeMonitor_ = nullptr;
    bool edgeCooldown_ = false;
    ULONGLONG leaveSinceMs_ = 0;

    // Data & cached layout metrics.
    std::unique_ptr<clipboard::Watcher> clipboardWatcher_;
    clipboard::Snapshot clipSnap_;
    std::vector<ClipCard> clipCards_;
    float clipContentH_ = 0.f;
    std::vector<recent::Entry> recentEntries_;
    std::vector<RecentRow> recentRows_;
    float recentContentH_ = 0.f;
    std::optional<D2D1_RECT_F> clipEmptyActionRect_;
    std::array<D2D1_RECT_F, sidebar::kSectionCount> headerActionRects_{};

    // Per-section scroll state.
    std::array<float, sidebar::kSectionCount> scroll_{};
    std::array<float, sidebar::kSectionCount> scrollTarget_{};
    std::array<double, sidebar::kSectionCount> scrollActiveUntil_{};
    std::array<bool, sidebar::kSectionCount> scrollHover_{};
    std::array<motion::Follow, sidebar::kSectionCount> scrollBarVis_{};
    int scrollDraggingSec_ = -1;
    float scrollDragOffset_ = 0.f;

    // Splitter drag state.
    int splitterHover_ = -1;
    int splitterDragging_ = -1;
    float splitterDragStartY_ = 0.f;
    sidebar::Layout splitterDragBaseLayout_;
    sidebar::SectionConfig splitterDragBaseCfg_;

    // Hover state.
    bool tracking_ = false;
    int headerHover_ = -1;
    int headerActionHover_ = -1;
    int clipCardHover_ = -1;
    bool clipDeleteHover_ = false;
    bool clipEmptyBtnHover_ = false;
    int recentRowHover_ = -1;
    bool recentRevealHover_ = false;
    kit::States states_;

    // Shell worker (recent files + file icons + Reveal).
    int iconPx_ = 32;
    std::map<std::wstring, CachedIcon> fileIcons_;
    std::mutex workerMu_;
    std::condition_variable workerCv_;
    bool workerStop_ = false;
    bool recentRequested_ = false;
    std::deque<IconJob> iconJobs_;
    std::deque<IconRead> iconResults_;
    std::deque<std::wstring> revealJobs_;
    std::thread workerThread_;
};

} // namespace atrium
