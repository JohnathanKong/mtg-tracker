#include "mtg_emblems.h"
#include <cassert>
int main() {
    using namespace mtg_emblems;
    assert(entryAt(0,1).custom==0 && entryAt(0,1).builtin==-1);
    assert(entryAt(1,1).builtin==0 && entryAt(3,1).builtin==2);
    assert(entryAt(0,0).builtin==0 && entryAt(2,0).builtin==2);
    assert(entryAt(-1,1).custom==-1 && entryAt(4,1).builtin==-1);
    assert(maxScroll(3)==0 && maxScroll(4)==37);
    for(int customCount=0;customCount<=100;++customCount) {
        const int count=customCount+kBuiltins;
        for(int scroll=0;scroll<=maxScroll(count);++scroll) {
            assert(clampScroll(scroll,count)==scroll);
            for(int y=0;y<kViewportHeight;++y) {
                const int index=tappedIndex(y,scroll,count);
                if(index<0) continue;
                const int slot=index-scroll/kRowStride;
                assert(slot>=0 && slot<kVisibleRows);
                assert(y>=rowOffset(scroll,slot) && y<rowOffset(scroll,slot)+kRowHeight);
                const auto entry=entryAt(index,customCount);
                assert((entry.custom>=0)!=(entry.builtin>=0));
            }
        }
        assert(clampScroll(-20,count)==0);
        assert(clampScroll(10000,count)==maxScroll(count));
    }
    assert(tappedIndex(0,0,4)==0);
    assert(tappedIndex(37,0,4)==-1);
    assert(tappedIndex(0,37,4)==-1);
    assert(tappedIndex(4,37,4)==1);
    assert(tappedIndex(122,37,4)==3);
    Saved s;
    assert(s.valid() && !s.contains(1));
    s.toggle(5);s.toggle(17);
    assert(s.count==2 && s.contains(17));
    s.toggle(5);assert(s.count==1 && !s.contains(5) && s.contains(17));
    auto restored=s;
    assert(restored.valid() && restored.contains(17));
    s=Saved{};assert(!s.contains(17));
    for(uint32_t i=1;i<=100;++i) s.toggle(i);
    s.toggle(101);assert(s.count==100 && !s.contains(101));
    s.retain([](uint32_t id){return id%2==0;});
    assert(s.count==50 && s.contains(100) && !s.contains(99));
    s.magic=0;assert(!s.valid());s.toggle(123);assert(s.valid() && s.count==1 && s.contains(123));
}
