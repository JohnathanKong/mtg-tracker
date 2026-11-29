#include "mtg_menu_slide.h"
#include <cassert>
#include <array>
int main() {
    using namespace mtg_menu_slide;
    std::array<uint16_t,360> old{},next{},out{};
    for(int x=0;x<360;++x) { old[x]=1000+x;next[x]=2000+x; }
    for(int shift=-360;shift<=360;++shift) {
        out.fill(0);
        copySpan(out.data(),next.data(),old.data(),16,328,shift);
        assert(out[15]==0 && out[344]==0);
        for(int x=16;x<344;++x) {
            const auto s=sourceAt(x,shift);
            assert(s.x>=0 && s.x<360);
            assert(out[x]==(s.outgoing?old[s.x]:next[s.x]));
        }
    }
    assert(offset(0,1)==360 && offset(0,-1)==-360);
    assert(offset(90000,1)==180 && offset(90000,-1)==-180);
    assert(offset(180000,1)==0 && offset(999999,-1)==0);
    for(int t=0;t<180000;t+=1000) assert(offset(t,1)>=offset(t+1000,1));
}
