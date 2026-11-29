#pragma once
#include <algorithm>

namespace mtg_scroll {
// All coordinates are native 360px, measured from the approved editor art.
// Five rows fit; the sixth is needed when a row is partially scrolled.
constexpr int kRowHeight = 30;
constexpr int kRowArtHeight = 28;
constexpr int kRowInsetY = 1;
constexpr int kViewportTop = 116;
constexpr int kViewportHeight = 150;
constexpr int kViewportBottom = kViewportTop + kViewportHeight;
constexpr int kVisibleRows = kViewportHeight / kRowHeight + 1;
constexpr int kListLeft = 36, kListRight = 305; // right exclusive
constexpr int kCheckX = 48, kIconX = 82, kIconWidth = 24;
constexpr int kLabelX = kIconX + kIconWidth + 5;
constexpr int kLabelRight = 299;
constexpr int kCountTop = 94, kCountBottom = 110;
constexpr int kScrollbarLeft = 309, kScrollbarRight = 323;
constexpr int kTrackTop = 126, kTrackBottom = 242;
constexpr int kThumbX = 312, kThumbWidth = 9, kThumbSourceHeight = 49;
constexpr int kDoneLeft = 100, kDoneRight = 260;
constexpr int kDoneTop = 284, kDoneBottom = 324;
constexpr bool isList(int x,int y) {
    return x>=kListLeft && x<kListRight && y>=kViewportTop && y<kViewportBottom;
}
constexpr bool isScrollbar(int x,int y) {
    return x>=kScrollbarLeft && x<kScrollbarRight && y>=kViewportTop && y<254;
}
constexpr bool isScrollGesture(int x,int y) {
    return isList(x,y) || isScrollbar(x,y);
}
constexpr bool isDone(int x,int y) {
    return x>=kDoneLeft && x<kDoneRight && y>=kDoneTop && y<kDoneBottom;
}
static_assert(kLabelX-kIconX-kIconWidth==5,"Editor text must start five pixels after icon");
static_assert(kRowInsetY+kRowArtHeight<=kRowHeight,"Editor row clips");

inline int maxScroll(int itemCount) {
    return std::max(0, itemCount * kRowHeight - kViewportHeight);
}
inline int clampScroll(int pixels, int itemCount) {
    return std::clamp(pixels, 0, maxScroll(itemCount));
}
inline int firstRow(int pixels) {
    return pixels / kRowHeight;
}
inline int rowOffset(int pixels) {
    return pixels % kRowHeight;
}
inline int tappedIndex(int y, int scrollPixels, int itemCount) {
    if (y < kViewportTop || y >= kViewportBottom) return -1;
    const int index = (scrollPixels + y - kViewportTop) / kRowHeight;
    return index < itemCount ? index : -1;
}
}
