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
    // Menu slides over the dashboard, never pushing or translating it.
    std::array<uint16_t,12> dashboard{},menu{},screen{};
    for(int i=0;i<12;++i) {dashboard[i]=100+i;menu[i]=200+i;}
    for(int moved=0;moved<=4;++moved) {
        const int top=upwardOverlay(screen.data(),dashboard.data(),menu.data(),3,4,moved);
        assert(top==4-moved);
        for(int y=0;y<4;++y) for(int x=0;x<3;++x)
            assert(screen[y*3+x]==(y<top?dashboard[y*3+x]:menu[(y-top)*3+x]));
    }
    // The logical window can DMA directly from the cached menu's first
    // 'moved' rows. At every possible position those bytes must exactly
    // match the composed overlay region; no source offset is required.
    constexpr int width=360,height=360;
    static std::array<uint16_t,width*height> under{},over{},frame{};
    for(int i=0;i<width*height;++i) {
        under[i]=uint16_t(i*7+123);
        over[i]=uint16_t(i*13+456);
    }
    for(int moved=0;moved<=height;++moved) {
        const int top=upwardOverlay(frame.data(),under.data(),over.data(),width,height,moved);
        assert(top==height-moved);
        assert(std::memcmp(frame.data(),under.data(),std::size_t(top)*width*2)==0);
        assert(std::memcmp(frame.data()+top*width,over.data(),std::size_t(moved)*width*2)==0);
    }
    assert(offset(kFirstMotionUs,1)<360);
    assert(offset(kFirstMotionUs,1)>0);
    assert(offset(0,1)==360 && offset(0,-1)==-360);
    assert(offset(90000,1)==180 && offset(90000,-1)==-180);
    assert(offset(180000,1)==0 && offset(999999,-1)==0);
    for(int t=0;t<180000;t+=1000) assert(offset(t,1)>=offset(t+1000,1));
}
