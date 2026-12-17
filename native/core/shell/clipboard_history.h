// Windows clipboard history reader and actions (WinRT Clipboard History API),
// running on a dedicated worker thread so UI painting never blocks.
#pragma once

#include "icon_image.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace atrium::clipboard {

enum class ItemKind { Text, Image, Files, Other };
enum class Status { Ok, Disabled, AccessDenied };

struct Item {
    std::wstring id;
    int64_t timestampFileTime = 0; // UTC FILETIME (100 ns ticks since 1601-01-01)
    ItemKind kind = ItemKind::Other;
    std::wstring text;              // preview text (first <= 1000 chars)
    IconImage image;                // scaled premultiplied BGRA thumbnail
    std::vector<std::wstring> files;
};

struct Snapshot {
    Status status = Status::Ok;
    std::vector<Item> items;
};

// Pure helpers (unit-tested).
std::wstring ClipTextPreview(std::wstring_view raw, size_t maxChars = 1000);
std::pair<int, int> FitImageBounds(int srcW, int srcH, int maxW, int maxH);

class Watcher {
public:
    // readyMsg receives TakePosted<Snapshot>(lParam); pasteDoneMsg receives wParam = 1 on success.
    Watcher(HWND notify, UINT readyMsg, UINT pasteDoneMsg);
    ~Watcher();
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    void RequestRefresh(float scale);
    void Delete(std::wstring id);
    void Clear();
    void Activate(std::wstring id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace atrium::clipboard
