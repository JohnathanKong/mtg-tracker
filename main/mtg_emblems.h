#pragma once
#include <algorithm>
#include <cstdint>
namespace mtg_emblems {
constexpr int kMax=100;
constexpr int pages(int count) { return (3+count+2)/3; }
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
