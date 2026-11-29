#include "mtg_emblems.h"
#include <cassert>
int main() {
    using namespace mtg_emblems;
    assert(pages(0)==1 && pages(1)==2 && pages(3)==2 && pages(4)==3 && pages(100)==35);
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
