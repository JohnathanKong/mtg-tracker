#include "mtg_ui_geometry.h"
#include <cassert>
int main() {
    using namespace mtg_ui;
    assert(safelyInside(kDelta));
    assert(safelyInside(kStatusBar));
    assert(kDelta.y+kDelta.h<=kStatusBar.y);
    assert(statusPullAt(87,65));
    assert(statusPullAt(109,65));
    assert(statusPullAt(132,65));
    assert(statusPullAt(180,65));
    assert(statusPullAt(265,65));
    assert(!statusPullAt(180,20));
    assert(!statusPullAt(86,110));
    assert(statusPullGesture(109,65,3,35));
    assert(!statusPullGesture(109,65,40,10));
    assert(!statusPullGesture(109,65,0,-35));
    assert(safelyInside(kOptionalLeft));
    assert(safelyInside(kOptionalRight));
    assert(safelyInside(kEditButton));
    assert(!safelyInside({10,275,120,42}));
    // Three plaques stay in the exact existing master-art viewport.
    assert(kDamageLeft==48 && kDamageRight==310);
    assert(kDamageTop==204 && kDamageBottom==247);
    assert(kDamageTravel==264);
    assert(damageControlAt(kDamageRemoveX,kDamageControlY)==-1);
    assert(damageControlAt(kDamageAddX,kDamageControlY)==1);
    assert(damageControlAt(14,200)==-1);
    assert(damageControlAt(345,249)==1);
    assert(damageControlAt(48,218)==0);
    assert(damageControlAt(310,218)==0);
    assert(damageControlAt(31,199)==0);
    assert(damageControlAt(326,250)==0);
    for(const auto &plaque:kPlayers)
        for(int x=plaque.x;x<plaque.x+plaque.w;++x)
            assert(damageControlAt(x,218)==0);
    assert(kDamageTravel>kDamageRight-kDamageLeft);
    assert(damageDragOffset(-100,0,1)==0);
    assert(damageDragOffset(100,0,2)==0);
    assert(damageDragOffset(-100,1,2)==0);
    assert(damageDragOffset(-400,0,2)==-264);
    assert(damageDragOffset(400,1,2)==264);
    assert(damageDragOffset(-35,0,2)==-35);
    assert(damageReleasePage(-67,0,2)==0);
    assert(damageReleasePage(-68,0,2)==1);
    assert(damageReleasePage(68,1,2)==0);
    assert(damageReleasePage(-200,1,2)==1);
    assert(damageReleasePage(200,0,2)==0);
    assert(isDamageSwipeRegion(230) && !isDamageSwipeRegion(280));
    assert(kOptionalLeft.x+kOptionalLeft.w < kOptionalRight.x);
    assert(kOptionalRight.x+kOptionalRight.w < kEditButton.x);
}
