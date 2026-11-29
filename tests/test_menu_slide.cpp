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
    // Incoming menu starts below the old dashboard and rises, never
    // replacing the old screen from top to bottom.
    std::array<uint16_t,12> dashboard{},menu{},screen{};
    for(int i=0;i<12;++i) {dashboard[i]=100+i;menu[i]=200+i;}
    for(int moved=0;moved<=4;++moved) {
        upward(screen.data(),dashboard.data(),menu.data(),3,4,moved);
        for(int y=0;y<4;++y) for(int x=0;x<3;++x) {
            const int source=y+moved;
            assert(screen[y*3+x]==(source<4?dashboard[source*3+x]:menu[(source-4)*3+x]));
        }
    }
    int end=360;
    int count=0;
    while(end>0) {
        const auto band=upwardBand(end,32);
        assert(band.end==end && band.start<end && band.start>=0);
        assert(band.end-band.start<=32);
        if(count==0) assert(band.start==328);
        end=band.start;
        ++count;
    }
    assert(count==12 && end==0);
    assert(offset(kFirstMotionUs,1)<360);
    assert(offset(kFirstMotionUs,1)>0);
    assert(offset(0,1)==360 && offset(0,-1)==-360);
    assert(offset(90000,1)==180 && offset(90000,-1)==-180);
    assert(offset(180000,1)==0 && offset(999999,-1)==0);
    for(int t=0;t<180000;t+=1000) assert(offset(t,1)>=offset(t+1000,1));
}
