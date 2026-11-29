#include "mtg_session.h"
#include "mtg_ui_geometry.h"
#include <cassert>
int main() {
    using namespace mtg_session;
    static_assert(!dimmed(179999999,0));
    static_assert(dimmed(180000000,0));
    static_assert(!dimmed(180000000,179999999));
    static_assert(kDimDuty<kBrightDuty);
    static_assert(elapsedSeconds(10,1000000,61000000)==70);
    static_assert(elapsedSeconds(10,0,61000000)==10);
    static_assert(elapsedSeconds(0,1000000,60999999)/60==0);
    static_assert(elapsedSeconds(0,1000000,61000000)/60==1);
    int damage[]={20,0,0,21};
    assert(!lost(1,9,damage,3));
    assert(lost(0,0,damage,3));
    assert(lost(40,10,damage,3));
    assert(lost(40,0,damage,4));
    damage[3]=20;assert(!lost(40,0,damage,4));
    assert(rimGold(180,7,247,211,140));
    assert(!rimGold(180,100,247,211,140));
    assert(!rimGold(180,7,10,70,30));
    const auto tint=redGold(247,211,140);
    assert(tint.r==247 && tint.g<tint.r/2 && tint.b<tint.r/2);
}
