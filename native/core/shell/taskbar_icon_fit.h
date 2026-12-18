// DESIGN.md §12: taskbar icons are scaled by their visible outline. An icon with transparent
// margins is cropped to its opaque bounds and scaled up (at most ×1.25) to fill the icon square;
// a full-bleed square icon (a tile) is left as it is. Only the taskbar uses this: Start menu and
// Launchpad keep the icons as the shell gives them.
#pragma once

#include "icon_image.h"
#include "shell_icon.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace atrium {

struct TaskbarIconFit {
    IconImage image;
    bool trimmed = false;
    float scale = 1.f; // the outline's scale relative to the source icon square
};

inline constexpr float kTaskbarIconMaxUpscale = 1.25f;

// Rows and columns holding a pixel with enough alpha to count as the icon's ink.
struct IconInkBounds {
    int left = 0, top = 0, right = 0, bottom = 0; // right/bottom exclusive
    bool Valid() const { return right > left && bottom > top; }
    bool Full(int w, int h) const { return left == 0 && top == 0 && right == w && bottom == h; }
};

inline IconInkBounds TaskbarIconInkBounds(const IconImage& img, uint8_t alphaThreshold = 16)
{
    if (img.Empty() || img.width <= 0 || img.height <= 0 || img.ByteSize() < static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4)
        return {};
    const uint8_t* data = img.Data();
    int left = img.width, top = img.height, right = 0, bottom = 0;
    for (int y = 0; y < img.height; ++y) {
        const uint8_t* row = data + static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4;
        for (int x = 0; x < img.width; ++x) {
            if (row[static_cast<size_t>(x) * 4 + 3] < alphaThreshold)
                continue;
            left = std::min(left, x);
            right = std::max(right, x + 1);
            top = std::min(top, y);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (right <= left || bottom <= top)
        return {};
    return {left, top, right, bottom};
}

// The icon fitted to the taskbar: cropped to its ink and scaled (≤ 1.25×) into its square.
// Returns the source image unchanged when the icon is full-bleed, empty, or already fills it.
inline TaskbarIconFit FitTaskbarIcon(const IconImage& img)
{
    TaskbarIconFit out;
    out.image = img;
    if (img.Empty() || img.width <= 0 || img.height <= 0 || IsFullBleedSquareIcon(img))
        return out;
    const IconInkBounds ink = TaskbarIconInkBounds(img);
    if (!ink.Valid() || ink.Full(img.width, img.height))
        return out;
    const float bw = float(ink.right - ink.left), bh = float(ink.bottom - ink.top);
    const float scale = std::min({1.25f, float(img.width) / bw, float(img.height) / bh});
    if (scale <= 1.f + 1e-4f)
        return out;
    const int w = img.width, h = img.height;
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    const uint8_t* src = img.Data();
    const float cx = (float(ink.left) + float(ink.right)) / 2.f, cy = (float(ink.top) + float(ink.bottom)) / 2.f;
    auto sample = [&](float sx, float sy, float* out4) {
        // Bilinear, premultiplied (values stay premultiplied).
        const float fx = std::clamp(sx, 0.f, float(w) - 1.f), fy = std::clamp(sy, 0.f, float(h) - 1.f);
        const int ix = int(fx), iy = int(fy);
        const int ix1 = std::min(ix + 1, w - 1), iy1 = std::min(iy + 1, h - 1);
        const float tx = fx - ix, ty = fy - iy;
        for (int c = 0; c < 4; ++c) {
            const float a = src[(static_cast<size_t>(iy) * w + ix) * 4 + c], b = src[(static_cast<size_t>(iy) * w + ix1) * 4 + c];
            const float d = src[(static_cast<size_t>(iy1) * w + ix) * 4 + c], e = src[(static_cast<size_t>(iy1) * w + ix1) * 4 + c];
            const float top = a + (b - a) * tx, bottomV = d + (e - d) * tx;
            out4[c] = top + (bottomV - top) * ty;
        }
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            // Pixel centre back to the source: scaled by `scale` around the source icon's centre
            // (the fitted ink is centred in the square, whatever its margins were).
            const float sx = cx + (float(x) + 0.5f - float(w) / 2.f) / scale - 0.5f;
            const float sy = cy + (float(y) + 0.5f - float(h) / 2.f) / scale - 0.5f;
            if (sx < float(ink.left) - 1.f || sx > float(ink.right) || sy < float(ink.top) - 1.f || sy > float(ink.bottom))
                continue;
            float px[4];
            sample(sx, sy, px);
            uint8_t* dst = &pixels[(static_cast<size_t>(y) * w + x) * 4];
            // Outside the source icon: nothing (the crop's edge pixels already fade by alpha).
            if (sx < 0.f || sx > float(w - 1) || sy < 0.f || sy > float(h - 1))
                continue;
            for (int c = 0; c < 4; ++c)
                dst[c] = static_cast<uint8_t>(std::lround(std::clamp(px[c], 0.f, 255.f)));
            for (int c = 0; c < 3; ++c)
                dst[c] = std::min(dst[c], dst[3]);
        }
    }
    out.image = IconImage::FromBgra(w, h, std::move(pixels));
    out.trimmed = true;
    out.scale = scale;
    return out;
}

// One taskbar icon in the bar's cache (Bar::CachedIcon): the fitted image and the id the
// renderer uses for its texture.
struct TaskbarIconEntry {
    uint64_t version = 0;
    int px = 0;
    uint64_t id = 0;
    std::shared_ptr<const IconImage> image;
};

// The taskbar's icon cache step (Bar::ResolveTaskIcon): the source icon is fetched and fitted to
// its outline once per version and pixel size. A cached entry already holds the fitted image and
// is reused as it is — the same id, no second fit (fitting a fitted image would shrink it again
// and re-upload its texture on every layout).
template<class Fetch>
std::optional<TaskbarIconEntry> ResolveTaskbarIcon(const TaskbarIconEntry* cached, uint64_t version, int px, uint64_t& nextId, Fetch&& fetch)
{
    if (cached && cached->version == version && cached->px == px && cached->image)
        return *cached;
    IconImage img = fetch();
    if (img.Empty())
        return std::nullopt;
    TaskbarIconFit fit = FitTaskbarIcon(img);
    return TaskbarIconEntry{version, px, nextId++, std::make_shared<const IconImage>(std::move(fit.image))};
}

} // namespace atrium
