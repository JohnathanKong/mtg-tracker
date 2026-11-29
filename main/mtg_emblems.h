#pragma once
#include <algorithm>
#include <cstdint>
namespace mtg_emblems {
constexpr int kMax=100;
// One list: custom effects first, then the three original built-ins.
// Identical index mapping is used for rendering and tap hit-testing.
constexpr int kBuiltins=3;
constexpr int kRowStride=41;
constexpr int kRowHeight=37;
constexpr int kViewportHeight=3*kRowStride;
constexpr int kVisibleRows=kViewportHeight/kRowStride+1;
struct Entry { int custom=-1,builtin=-1; };
constexpr Entry entryAt(int index,int customCount) {
    if(index<0 || index>=customCount+kBuiltins) return {};
    return index<customCount?Entry{index,-1}:Entry{-1,index-customCount};
}
constexpr int maxScroll(int count) {
    return std::max(0,count*kRowStride-(kRowStride-kRowHeight)-kViewportHeight);
}
constexpr int clampScroll(int pixels,int count) {
    return std::clamp(pixels,0,maxScroll(count));
}
constexpr int rowOffset(int scroll,int slot) {
    return slot*kRowStride-scroll%kRowStride;
}
constexpr int tappedIndex(int y,int scroll,int count) {
    if(y<0 || y>=kViewportHeight) return -1;
    const int position=y+scroll;
    const int index=position/kRowStride;
    return index<count && position%kRowStride<kRowHeight?index:-1;
}
// Separate NVS record: preserve existing life/counter/built-in effect saves.
struct Saved {
    uint32_t magic=0x4D54454D;
    uint32_t count=0;
    uint32_t ids[kMax]{};
    bool valid() const {return magic==0x4D54454D && count<=kMax;}
    bool contains(uint32_t id) const {
        return valid() && std::find(ids,ids+count,id)!=ids+count;
    }
    void toggle(uint32_t id) {
        if(!valid()) *this=Saved{};
        auto *end=ids+count;
        auto *found=std::find(ids,end,id);
        if(found!=end) {*found=ids[--count];ids[count]=0;}
        else if(count<kMax) ids[count++]=id;
    }
    template<class Keep> void retain(Keep keep) {
        if(!valid()) {*this=Saved{};return;}
        uint32_t next=0;
        for(uint32_t i=0;i<count;++i) if(keep(ids[i])) ids[next++]=ids[i];
        for(uint32_t i=next;i<count;++i) ids[i]=0;
        count=next;
    }
};
}
