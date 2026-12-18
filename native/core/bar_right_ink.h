// DESIGN.md §12: neighbouring bottom-bar slots touch, with half of the fixed visible gap inset
// on each side of the ink. Other edges retain the app plate's air and the app spacing.
// The ink widths below follow the painters that draw
// the glyphs (bar_painter.cpp, bar_extras_painter.cpp, ime_glyph.cpp, wifi_glyph.cpp,
// battery_glyph.cpp); they are kept here so layout, previews and tests share one derivation.
#pragma once

#include "design_tokens.h"
#include "render/icon.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace atrium::dockink {

// DESIGN.md §12: tray, notification, overflow and similar entry icons: live area = icon square × 0.54.
inline constexpr float kGlyphPart = 0.54f;

// One of Atrium's icons in a `live` live area (render/icon.h: k = (live − stroke) / 18, stroke in
// proportion to the small size, the path's bounds on the 24 grid).
inline float IconInkWidth(Icon icon, float live)
{
    const float stroke = live * design::kIconSmStroke / design::kIconSmLive;
    const float k = (live - stroke) / kIconGridSpan;
    const IconShape& shape = kIconShapes[static_cast<size_t>(icon)];
    const float span = (shape.right - shape.left) * k;
    return shape.filled ? span : span + stroke;
}

// An entry symbol: DrawIcon(..., BarIcon(size * kGlyphPart)) (bar_painter.cpp DrawItem).
inline float SymbolInkWidth(Icon icon, float iconPx) { return IconInkWidth(icon, iconPx * kGlyphPart); }

// Tray overflow chevron (#tray).
inline float TrayChevronInk(float iconPx) { return SymbolInkWidth(Icon::ChevronUp, iconPx); }
// Notification bell (#notify).
inline float BellInk(float iconPx) { return SymbolInkWidth(Icon::Bell, iconPx); }
// Tray pin: the 20 DIP image in its slot (bar_layout.cpp: Px(20, scale)).
inline float TrayPinInk(float scale) { return 20.f * scale; }
// Folder stacks (#stacks): BarExtrasPainter::DrawStacks, box 0.74 of the icon square, stroke 0.075 of it.
inline float StacksInk(float iconPx)
{
    const float s = iconPx * 0.74f;
    return s + std::max(1.f, s * 0.075f);
}
// Now playing (#music): BarExtrasPainter::DrawMusic, box 0.80 of the icon square, five bars at
// 0.11 + four gaps at 0.0925 of it.
inline float MusicInk(float iconPx) { return iconPx * 0.80f * (5 * 0.11f + 4 * 0.0925f); }
// Input method (#ime): em = 0.64 of the icon square (bar_painter.cpp DrawItem), the widest glyph
// 가 is 0.834 em wide (ime_glyph_data.h; DESIGN §7 "the entry takes the widest 가").
inline float ImeInk(float iconPx) { return iconPx * 0.64f * 0.834f; }
// The status ring (bar_painter.cpp DrawStatus): radius 0.44 h each side plus its stroke.
inline float StatusRingInk(float iconPx) { return iconPx * 0.88f + std::max(1.5f, iconPx * 0.07f); }
// The Wi-Fi fan of DrawStatus: DrawConnectionSymbol radius 0.62 h, 78° span, stroke 0.19 r
// (wifi_glyph.cpp; the outer band's 0.905 radius and the angle's half-sine).
inline float WifiFanInk(float radius)
{
    constexpr float kHalfSine = 0.62932039f; // sin(39°)
    return 2.f * 0.905f * radius * kHalfSine + 0.19f * radius;
}
// The Wi-Fi / network glyph of the status entry (wifi style): radius 0.62 of the icon square.
inline float StatusWifiInk(float iconPx) { return WifiFanInk(iconPx * 0.62f); }
// The network icon (Ethernet, Plane) in the wifi style or the icons style: StatusMark(em).
inline float StatusNetworkIconInk(bool wifi, float em) { return wifi ? WifiFanInk(em * 0.62f) : IconInkWidth(Icon::Ethernet, em); }
// The speaker of the icons style (bar_painter.cpp DrawStatusSpeakerIcon): glyph = 0.54 of the
// plate, cone and three waves at 0.90 of it.
inline float SpeakerInk(float plate) { return 0.90f * kGlyphPart * plate; }
// The battery of the icons style: battery_glyph.h, width 0.96 of the glyph = 0.54 of the plate.
inline float BatteryInk(float plate) { return 0.96f * kGlyphPart * plate; }

// The status entry's ink width: the ring or the single network glyph, or in the icons style the
// group's span (slots pitch apart) to its last glyph's right edge.
inline float StatusInk(std::wstring_view style, bool connected, bool wifi, bool audio, bool battery, float iconPx, float plate, float pitch)
{
    if (style != L"icons") {
        if (style == L"ring" && (audio || battery))
            return StatusRingInk(iconPx);
        if (connected && wifi)
            return StatusWifiInk(iconPx);
        return IconInkWidth(connected ? Icon::Ethernet : Icon::Plane, iconPx * 0.62f);
    }
    const float glyph = plate * kGlyphPart;
    float widest = WifiFanInk(glyph * 0.46f);
    if (audio)
        widest = std::max(widest, SpeakerInk(plate));
    if (battery)
        widest = std::max(widest, BatteryInk(plate));
    const int slots = 1 + int(audio) + int(battery);
    return float(slots - 1) * pitch + widest;
}

inline int SlotForInk(float ink, int padding) { return int(std::ceil(ink)) + padding; }

// Use the widest possible status glyph box for the internal pitch, independent of app spacing.
inline float CompactStatusPitch(float plate, int padding) { return std::ceil(BatteryInk(plate)) + float(padding); }

} // namespace atrium::dockink
