#include "mtg_scroll.h"
#include <cassert>

int main() {
    using namespace mtg_scroll;
    static_assert(kVisibleRows==6);
    static_assert(kLabelX-kIconX-kIconWidth==5);
    assert(maxScroll(0)==0);
    assert(maxScroll(5)==0);
    assert(maxScroll(6)==30);
    assert(maxScroll(17)==360);
    assert(clampScroll(-50,8)==0);
    assert(clampScroll(100000,8)==maxScroll(8));
    assert(firstRow(77)==2);
    assert(rowOffset(77)==17);
    assert(tappedIndex(116,0,17)==0);
    assert(tappedIndex(146,0,17)==1);
    assert(tappedIndex(116,29,17)==0);
    assert(tappedIndex(117,29,17)==1);
    assert(tappedIndex(265,29,17)==5);
    assert(tappedIndex(115,29,17)==-1);
    assert(tappedIndex(266,29,17)==-1);
    assert(tappedIndex(120,0,0)==-1);
    assert(isList(36,116));
    assert(isList(304,265));
    assert(!isList(305,150));
    assert(isScrollbar(316,120));
    assert(isScrollbar(316,250));
    assert(!isList(316,180));
    assert(isScrollGesture(316,180));
    assert(isDone(180,305));
    assert(!isDone(180,266));
    assert(!isDone(180,55));
    assert(!isScrollGesture(180,305));
}
