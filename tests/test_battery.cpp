#include "mtg_battery.h"
#include <cassert>
int main() {
    using namespace mtg_battery;
    static_assert(dividerInputMv(2500)==5000);
    static_assert(dividerInputMv(1850)==3700);
    static_assert(dividerInputMv(-1)==-1);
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
