// Windows clipboard history reader and actions on a dedicated WinRT worker thread.
#include "shell/clipboard_history.h"

#include "log.h"
#include "posted.h"

#include <wincodec.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Storage.h>
#include <winrt/base.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace atrium::clipboard {

namespace dt = winrt::Windows::ApplicationModel::DataTransfer;
namespace ws = winrt::Windows::Storage;
namespace wss = winrt::Windows::Storage::Streams;

namespace {

constexpr float kImageMaxWDip = 352.f;
constexpr float kImageMaxHDip = 160.f;
constexpr uint32_t kMaxImageBytes = 16u * 1024u * 1024u;
constexpr size_t kMaxCachedImages = 64;

bool DecodeScaledImage(IWICImagingFactory* wic, const std::vector<uint8_t>& bytes, int maxW, int maxH, IconImage& out)
{
    if (!wic || bytes.empty() || maxW <= 0 || maxH <= 0)
        return false;
    winrt::com_ptr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.put())))
        return false;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))))
        return false;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.put())))
        return false;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.put())))
        return false;
    UINT srcW = 0, srcH = 0;
    if (FAILED(frame->GetSize(&srcW, &srcH)) || srcW == 0 || srcH == 0)
        return false;

    const auto [dstW, dstH] = FitImageBounds(static_cast<int>(srcW), static_cast<int>(srcH), maxW, maxH);
    winrt::com_ptr<IWICBitmapSource> source = frame;
    if (dstW != static_cast<int>(srcW) || dstH != static_cast<int>(srcH)) {
        winrt::com_ptr<IWICBitmapScaler> scaler;
        if (FAILED(wic->CreateBitmapScaler(scaler.put())) ||
            FAILED(scaler->Initialize(frame.get(), static_cast<UINT>(dstW), static_cast<UINT>(dstH), WICBitmapInterpolationModeFant)))
            return false;
        source = scaler;
    }

    winrt::com_ptr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(source.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;

    const UINT stride = static_cast<UINT>(dstW) * 4u;
    std::vector<uint8_t> pixels(static_cast<size_t>(stride) * static_cast<size_t>(dstH));
    if (FAILED(conv->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data())))
        return false;
    out = IconImage::FromBgra(dstW, dstH, std::move(pixels));
    return !out.Empty();
}

bool ReadBitmapStream(const wss::RandomAccessStreamReference& ref, std::vector<uint8_t>& outBytes)
{
    auto stream = ref.OpenReadAsync().get();
    if (!stream)
        return false;
    const uint64_t size = stream.Size();
    if (size == 0 || size > kMaxImageBytes)
        return false;
    wss::DataReader reader(stream.GetInputStreamAt(0));
    const uint32_t loaded = reader.LoadAsync(static_cast<uint32_t>(size)).get();
    if (loaded == 0)
        return false;
    outBytes.resize(loaded);
    reader.ReadBytes(outBytes);
    return true;
}

int64_t DateTimeToFileTime(winrt::Windows::Foundation::DateTime time) { return static_cast<int64_t>(winrt::clock::to_file_time(time).value); }

bool FindHistoryItem(const std::wstring& id, dt::ClipboardHistoryItem& outItem)
{
    const auto res = dt::Clipboard::GetHistoryItemsAsync().get();
    if (res.Status() != dt::ClipboardHistoryItemsResultStatus::Success)
        return false;
    for (const auto& item : res.Items()) {
        if (item.Id() == id) {
            outItem = item;
            return true;
        }
    }
    return false;
}

} // namespace

std::wstring ClipTextPreview(std::wstring_view raw, size_t maxChars)
{
    // The words, not the indentation or blank lines around them.
    const size_t first = raw.find_first_not_of(L" \t\r\n");
    raw = first == std::wstring_view::npos ? std::wstring_view{} : raw.substr(first, raw.find_last_not_of(L" \t\r\n") - first + 1);
    std::wstring out;
    out.reserve(std::min(raw.size(), maxChars));
    for (size_t i = 0; i < raw.size() && out.size() < maxChars; ++i) {
        const wchar_t ch = raw[i];
        if (ch == L'\r') {
            if (i + 1 < raw.size() && raw[i + 1] == L'\n')
                ++i;
            out.push_back(L'\n');
            continue;
        }
        // Avoid splitting a UTF-16 surrogate pair at the cap.
        if (IS_HIGH_SURROGATE(ch) && out.size() + 1 >= maxChars)
            break;
        out.push_back(ch);
    }
    return out;
}

std::pair<int, int> FitImageBounds(int srcW, int srcH, int maxW, int maxH)
{
    if (srcW <= 0 || srcH <= 0 || maxW <= 0 || maxH <= 0)
        return {0, 0};
    if (srcW <= maxW && srcH <= maxH)
        return {srcW, srcH};
    const double sx = static_cast<double>(maxW) / static_cast<double>(srcW);
    const double sy = static_cast<double>(maxH) / static_cast<double>(srcH);
    const double scale = std::min(sx, sy);
    return {std::max(1, static_cast<int>(std::lround(srcW * scale))), std::max(1, static_cast<int>(std::lround(srcH * scale)))};
}

struct Watcher::Impl {
    struct Action {
        enum class Kind { Refresh, Delete, Clear, Activate };
        Kind kind = Kind::Refresh;
        std::wstring id;
    };

    HWND notify = nullptr;
    UINT readyMsg = 0;
    UINT pasteDoneMsg = 0;

    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
    bool refreshQueued = false;
    float scale = 1.f;
    std::deque<Action> actions;
    std::thread thread;

    winrt::com_ptr<IWICImagingFactory> wic;
    struct CachedImage {
        int maxW = 0, maxH = 0;
        IconImage image;
    };
    std::unordered_map<std::wstring, CachedImage> imageCache;

    Impl(HWND n, UINT ready, UINT paste) : notify(n), readyMsg(ready), pasteDoneMsg(paste)
    {
        thread = std::thread([this] { Run(); });
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
    ~Impl()
    {
        {
            std::lock_guard lock(mu);
            stop = true;
            actions.clear();
        }
        cv.notify_all();
        if (thread.joinable())
            thread.join();
    }

    void QueueRefresh(float s)
    {
        {
            std::lock_guard lock(mu);
            scale = std::clamp(s, 1.f, 4.f);
            refreshQueued = true;
        }
        cv.notify_one();
    }

    void QueueAction(Action::Kind kind, std::wstring id = {})
    {
        {
            std::lock_guard lock(mu);
            actions.push_back({kind, std::move(id)});
        }
        cv.notify_one();
    }

    void ReadItem(const dt::ClipboardHistoryItem& raw, int maxW, int maxH, Item& out)
    {
        out.id = std::wstring(raw.Id());
        out.timestampFileTime = DateTimeToFileTime(raw.Timestamp());
        const auto view = raw.Content();
        if (!view)
            return;

        if (view.Contains(dt::StandardDataFormats::StorageItems())) {
            const auto storageItems = view.GetStorageItemsAsync().get();
            for (const auto& si : storageItems) {
                const auto path = si.Path();
                if (!path.empty())
                    out.files.emplace_back(path);
            }
            if (!out.files.empty()) {
                out.kind = ItemKind::Files;
                return;
            }
        }

        if (view.Contains(dt::StandardDataFormats::Bitmap())) {
            out.kind = ItemKind::Image;
            if (const auto it = imageCache.find(out.id); it != imageCache.end() && it->second.maxW == maxW && it->second.maxH == maxH) {
                out.image = it->second.image;
                return;
            }
            const auto bmpRef = view.GetBitmapAsync().get();
            std::vector<uint8_t> bytes;
            if (bmpRef && ReadBitmapStream(bmpRef, bytes)) {
                if (!wic)
                    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()));
                if (DecodeScaledImage(wic.get(), bytes, maxW, maxH, out.image)) {
                    if (imageCache.size() >= kMaxCachedImages)
                        imageCache.clear();
                    imageCache[out.id] = {maxW, maxH, out.image};
                }
            }
            return;
        }

        if (view.Contains(dt::StandardDataFormats::Text())) {
            const auto text = view.GetTextAsync().get();
            out.kind = ItemKind::Text;
            out.text = ClipTextPreview(std::wstring_view(text));
        }
    }

    void FetchAndPost(float currentScale)
    {
        auto snap = std::make_unique<Snapshot>();
        try {
            if (!dt::Clipboard::IsHistoryEnabled()) {
                snap->status = Status::Disabled;
                imageCache.clear();
                PostOwned(notify, readyMsg, 0, std::move(snap));
                return;
            }
            const auto res = dt::Clipboard::GetHistoryItemsAsync().get();
            const auto status = res.Status();
            if (status == dt::ClipboardHistoryItemsResultStatus::AccessDenied) {
                snap->status = Status::AccessDenied;
                PostOwned(notify, readyMsg, 0, std::move(snap));
                return;
            }
            if (status == dt::ClipboardHistoryItemsResultStatus::ClipboardHistoryDisabled) {
                snap->status = Status::Disabled;
                imageCache.clear();
                PostOwned(notify, readyMsg, 0, std::move(snap));
                return;
            }
            const int maxW = std::max(1, static_cast<int>(std::lround(kImageMaxWDip * currentScale)));
            const int maxH = std::max(1, static_cast<int>(std::lround(kImageMaxHDip * currentScale)));
            const auto items = res.Items();
            snap->items.reserve(items.Size());
            for (const auto& raw : items) {
                try {
                    Item entry;
                    ReadItem(raw, maxW, maxH, entry);
                    if (!entry.id.empty() && entry.kind != ItemKind::Other)
                        snap->items.push_back(std::move(entry));
                } catch (const winrt::hresult_error&) {
                }
            }
        } catch (const winrt::hresult_error& e) {
            snap->status = e.code() == E_ACCESSDENIED ? Status::AccessDenied : Status::Ok;
            Log(L"clipboard: fetch failed hr=0x%08X", static_cast<unsigned>(e.code()));
        }
        PostOwned(notify, readyMsg, 0, std::move(snap));
    }

    void RunAction(const Action& act, float currentScale)
    {
        try {
            if (act.kind == Action::Kind::Delete) {
                dt::ClipboardHistoryItem target{nullptr};
                if (FindHistoryItem(act.id, target))
                    dt::Clipboard::DeleteItemFromHistory(target);
                imageCache.erase(act.id);
                FetchAndPost(currentScale);
            } else if (act.kind == Action::Kind::Clear) {
                dt::Clipboard::ClearHistory();
                imageCache.clear();
                FetchAndPost(currentScale);
            } else if (act.kind == Action::Kind::Activate) {
                bool ok = false;
                dt::ClipboardHistoryItem target{nullptr};
                if (FindHistoryItem(act.id, target)) {
                    const auto res = dt::Clipboard::SetHistoryItemAsContent(target);
                    ok = res == dt::SetHistoryItemAsContentStatus::Success;
                }
                PostMessageW(notify, pasteDoneMsg, ok ? 1 : 0, 0);
            }
        } catch (const winrt::hresult_error& e) {
            Log(L"clipboard: action %d failed hr=0x%08X", static_cast<int>(act.kind), static_cast<unsigned>(e.code()));
            if (act.kind == Action::Kind::Activate)
                PostMessageW(notify, pasteDoneMsg, 0, 0);
        }
    }

    void Run()
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        winrt::event_token histToken{}, enabledToken{};
        try {
            histToken = dt::Clipboard::HistoryChanged([this](const auto&, const auto&) {
                {
                    std::lock_guard lock(mu);
                    if (stop)
                        return;
                    refreshQueued = true;
                }
                cv.notify_one();
            });
            enabledToken = dt::Clipboard::HistoryEnabledChanged([this](const auto&, const auto&) {
                {
                    std::lock_guard lock(mu);
                    if (stop)
                        return;
                    refreshQueued = true;
                }
                cv.notify_one();
            });
        } catch (const winrt::hresult_error& e) {
            Log(L"clipboard: subscribe failed hr=0x%08X", static_cast<unsigned>(e.code()));
        }

        for (;;) {
            Action act;
            bool hasAction = false;
            bool doRefresh = false;
            float currentScale = 1.f;
            {
                std::unique_lock lock(mu);
                cv.wait(lock, [this] { return stop || refreshQueued || !actions.empty(); });
                if (stop)
                    break;
                currentScale = scale;
                if (!actions.empty()) {
                    act = std::move(actions.front());
                    actions.pop_front();
                    hasAction = true;
                } else if (refreshQueued) {
                    refreshQueued = false;
                    doRefresh = true;
                }
            }
            if (hasAction)
                RunAction(act, currentScale);
            else if (doRefresh)
                FetchAndPost(currentScale);
        }

        try {
            if (histToken.value)
                dt::Clipboard::HistoryChanged(histToken);
            if (enabledToken.value)
                dt::Clipboard::HistoryEnabledChanged(enabledToken);
        } catch (const winrt::hresult_error&) {
        }
        wic = nullptr;
        imageCache.clear();
        winrt::uninit_apartment();
    }
};

Watcher::Watcher(HWND notify, UINT readyMsg, UINT pasteDoneMsg) : impl_(std::make_unique<Impl>(notify, readyMsg, pasteDoneMsg)) {}

Watcher::~Watcher() = default;

void Watcher::RequestRefresh(float scale) { impl_->QueueRefresh(scale); }

void Watcher::Delete(std::wstring id) { impl_->QueueAction(Impl::Action::Kind::Delete, std::move(id)); }

void Watcher::Clear() { impl_->QueueAction(Impl::Action::Kind::Clear); }

void Watcher::Activate(std::wstring id) { impl_->QueueAction(Impl::Action::Kind::Activate, std::move(id)); }

} // namespace atrium::clipboard
