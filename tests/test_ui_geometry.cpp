#include "mtg_ui_geometry.h"
#include <cassert>
int main() {
    using namespace mtg_ui;
    assert(isMainMenuSwipe(335,0,-100));
    assert(isMainMenuSwipe(280,20,-80));
    assert(isMainMenuSwipe(280,-20,-80));
    assert(isMainMenuSwipe(250,0,-55));
    assert(!isMainMenuSwipe(249,0,-100));
    assert(!isMainMenuSwipe(280,0,-54));
    assert(!isMainMenuSwipe(280,100,-15));
    assert(!isMainMenuSwipe(280,-100,-15));
    assert(!isMainMenuSwipe(280,80,-60));
    assert(!isMainMenuSwipe(280,0,100));
    assert(!isMainMenuSwipe(280,0,0));
    assert(safelyInside(kDelta));
    assert(safelyInside(kEffectsPlaque));
    assert(safelyInside(kBatteryPlaque));
    assert(kDelta.y+kDelta.h<=55);
    assert(contains(kEffectsPlaque,82,164));
    assert(contains(kBatteryPlaque,280,164));
    assert(!contains(kEffectsPlaque,180,164));
    assert(!contains(kBatteryPlaque,82,164));
    assert(!contains(kEffectsPlaque,180,40));
    assert(contains(kMenuStart,180,271));
    assert(contains(kMenuStartSaved,180,251));
    assert(contains(kMenuCancel,180,293));
    assert(!contains(kMenuStartSaved,180,293));
    assert(!contains(kMenuCancel,180,251));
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
