#include "mtg_battery.h"
#include <cassert>
int main() {
    using namespace mtg_battery;
    static_assert(dividerInputMv(2500)==5000);
    static_assert(dividerInputMv(1850)==3700);
    static_assert(dividerInputMv(-1)==-1);
    static_assert(estimatePercent(-1)==kUnknown);
    static_assert(estimatePercent(0)==kUnknown);
    static_assert(estimatePercent(2999)==kUnknown);
    static_assert(estimatePercent(3300)==0);
    static_assert(estimatePercent(3750)==40);
    static_assert(estimatePercent(4200)==100);
    static_assert(estimatePercent(4300)==kUnknown);
    static_assert(estimatePercent(4700)==kUsb);
    static_assert(estimatePercent(5000)==kUsb);
    static_assert(estimatePercent(6000)==kUnknown);
    for(int v=3000;v<4250;++v) assert(estimatePercent(v)<=estimatePercent(v+1));
    History<3> h;
    Sample out[3];
    assert(h.snapshot(out,3)==0);
    for(unsigned i=1;i<=5;++i) h.push({i,1000,1850,3700});
    assert(h.snapshot(out,3)==3);
    assert(out[0].uptimeSec==3 && out[2].uptimeSec==5);
    assert(h.snapshot(out,1)==1 && out[0].uptimeSec==5);
    assert(h.snapshot(out,0)==0);
    assert(out[0].senseMv==3700);
}
