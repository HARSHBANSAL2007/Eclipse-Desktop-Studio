#pragma once

#include "graphics.h"
#include <algorithm>
#include <cmath>

namespace brim {
// Brim's layout(t), panel(), and tick() expressed in device-independent pixels.
constexpr float CompactWidth = 260, CompactHeight = 38, ExpandedWidth = 440, ExpandedHeight = 228;
constexpr float Side = 20, Top = 8, Tail = 14;

inline Rect Mix(Rect first, Rect second, float t) {
    return {std::lerp(first.left, second.left, t), std::lerp(first.top, second.top, t),
            std::lerp(first.right, second.right, t), std::lerp(first.bottom, second.bottom, t)};
}

struct Panel {
    explicit Panel(Rect body) : box(body) {}
    Rect box;

    float Width() const { return box.right - box.left; }
    float Center() const { return (box.left + box.right) * 0.5f; }
    float Content() const { return box.top + 50; }
    Rect Tab(int index) const { return Box(box.left + 14 + static_cast<float>(index) * 32, box.top + 12, 28, 28); }
    Rect Status() const { return {box.left + 275, box.top + 12, box.right - 16, box.top + 40}; }
    Rect ContentBox() const { return Box(box.left + 20, Content(), Width() - 40, box.bottom - Content() - 14); }
    Rect Web(size_t index) const {
        const float width = (Width() - 56) / 3;
        return Box(box.left + 20 + static_cast<float>(index % 3) * (width + 8),
                   Content() + static_cast<float>(index / 3) * 64, width, 56);
    }
    Rect Agent(size_t index) const {
        const float width = (Width() - 64) / 4;
        return Box(box.left + 20 + static_cast<float>(index) * (width + 8), Content(), width, 70);
    }
    Rect Shelf(size_t index) const {
        const float width = (Width() - 72) / 5;
        const auto content = ContentBox();
        const float height = std::min(70.0f, (content.bottom - content.top - 23) / 2);
        return Box(box.left + 20 + static_cast<float>(index % 5) * (width + 8),
                   Content() + static_cast<float>(index / 5) * (height + 7), width, height);
    }
    Rect Cover() const { return Box(box.left + 20, Content(), 80, 80); }
    Rect Title() const { return Box(box.left + 116, Content() + 14, Width() - 136, 22); }
    Rect Artist() const { return Box(box.left + 116, Content() + 40, Width() - 136, 20); }
    Rect Timeline() const { return Box(box.left + 20, Content() + 100, Width() - 40, 4); }
    Rect Previous() const { return Box(Center() - 70, Content() + 126, 32, 32); }
    Rect Play() const { return Box(Center() - 18, Content() + 124, 36, 36); }
    Rect Next() const { return Box(Center() + 38, Content() + 126, 32, 32); }
    Rect Display() const { return Box(box.left + 20, Content(), 56, 124); }
    Rect Volume() const { return Box(box.left + 84, Content(), 56, 124); }
    Rect Power() const { return Box(box.left + 20, Content() + 132, Width() - 40, 28); }
    Rect Tile(int index) const {
        const float width = (Width() - 152 - 20 - 16) / 3;
        return Box(box.left + 152 + static_cast<float>(index % 3) * (width + 8),
                   Content() + static_cast<float>(index / 3) * 66, width, 58);
    }
};

inline Rect SmallCover(Rect pill) { return Box(pill.left + 7, pill.top + 6, 26, 26); }
inline Rect SmallTitle(Rect pill) { return {pill.left + 42, pill.top, pill.right - 44, pill.bottom}; }
inline Rect Bars(Rect pill) { return Box(pill.right - 34, pill.top + 12, 20, 14); }

inline float Ease(float current, float target, float elapsedMs, float speedMs) {
    const float factor = 1 - std::pow(0.78f, elapsedMs * 250 / (16 * speedMs));
    return std::lerp(current, target, factor);
}
}
