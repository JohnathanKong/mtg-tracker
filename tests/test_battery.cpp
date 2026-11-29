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
    // Alternating loads must not show the reported 94 -> 80 -> 92 -> 94
    // bounce. Confirm the first estimate from three readings.
    DischargeFilter filter;
    assert(filter.observe(4700)==kUsb);
    assert(filter.observe(4140)==kUnknown);
    assert(filter.observe(4000)==kUnknown);
    assert(filter.observe(4120)==92);
    for(int i=0;i<12;++i) {
        int previous=filter.displayed;
        const int mv[]={4140,4000,4120,4140};
        const int current=filter.observe(mv[i%4]);
        assert(current<=previous && current>=previous-1);
    }
    // Single bad conversion cannot make the displayed level dive.
    int previous=filter.displayed;
    assert(filter.observe(3300)>=previous-1);
    assert(filter.observe(4140)<=previous);
    // A sustained lower voltage changes the display gradually.
    previous=filter.displayed;
    for(int i=0;i<9;++i) filter.observe(3900);
    assert(filter.displayed<previous);
    assert(filter.displayed>=previous-3);
    // Persistent low battery bypasses the slow decline rule.
    for(int i=0;i<5;++i) filter.observe(3400);
    assert(filter.displayed<=5);
    previous=filter.displayed;
    for(int i=0;i<6;++i) assert(filter.observe(4140)==previous);
    // One USB-like spike cannot reset the battery session.
    assert(filter.observe(4700)==previous);
    assert(filter.observe(4140)==previous);
    assert(filter.observe(4700)==previous);
    assert(filter.observe(4700)==kUsb);
    // A new discharge session can start at a higher level.
    assert(filter.observe(4200)==kUnknown);
    assert(filter.observe(4200)==kUnknown);
    assert(filter.observe(4200)==100);
    assert(filter.observe(-1)==100);
    assert(filter.observe(-1)==100);
    assert(filter.observe(-1)==kUnknown);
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
