#pragma once
namespace mtg_ui {
struct Rect { int x,y,w,h; };
constexpr int kCenter=180;
constexpr int kInnerSafeRadius=170;
// Native 360px coordinates measured from the approved master artwork.
constexpr Rect kOptionalLeft{59,264,88,32};
constexpr Rect kOptionalRight{153,264,88,32};
constexpr Rect kEditButton{250,264,47,32};
constexpr Rect kPlayers[3]={{48,204,87,44},{136,204,87,44},{224,204,87,44}};
constexpr Rect kLife{135,111,90,43};
// Exact native button bounds from the two approved menu art assets.
constexpr Rect kMenuStart{65,250,230,45};
constexpr Rect kMenuStartSaved{74,237,212,36};
constexpr Rect kMenuCancel{82,275,196,35};
// Temporary badge in the artwork only, clear of the fixed HUD and SYNC ART.
constexpr Rect kDelta{135,24,90,30};
// Tiny elapsed time above the transient change badge.
constexpr Rect kGameTimer{146,14,68,10};
// Repurpose the existing CASTS / TAX plaques, without moving their borders.
constexpr Rect kEffectsPlaque{27,150,110,28};
constexpr Rect kBatteryPlaque{223,150,111,28};
constexpr Rect kEffectsInterior{36,153,93,22};
constexpr Rect kBatteryInterior{231,153,99,22};
// Active Effects keeps the original popup bounds and row geometry.
constexpr Rect kEffectList{53,112,254,123};
constexpr Rect kEffectDone{118,247,124,34};
constexpr Rect kCasts{99,153,33,21};
constexpr Rect kTax{285,153,45,21};
// The damage carousel uses the existing master-art plaque geometry.
// Keep the side jewels and title outside the moving viewport.
constexpr int kDamageLeft=kPlayers[0].x;
constexpr int kDamageRight=kPlayers[2].x+kPlayers[2].w-1;
constexpr int kDamageTop=kPlayers[0].y;
constexpr int kDamageBottom=kPlayers[0].y+kPlayers[0].h-1;
constexpr int kDamageTravel=3*(kPlayers[1].x-kPlayers[0].x);
constexpr int kDamageCommitThreshold=68;
// Visible control centers match the original side jewels. Their hit zones
// extend vertically and outward, but never into the three moving plaques.
constexpr int kDamageRemoveX=31,kDamageAddX=326,kDamageControlY=218;
constexpr Rect kDamageRemoveHit{14,200,34,50};
constexpr Rect kDamageAddHit{311,200,35,50};
constexpr int damageControlAt(int x,int y) {
    if (y<200 || y>=250) return 0;
    if (x>=kDamageRemoveHit.x && x<kDamageRemoveHit.x+kDamageRemoveHit.w) return -1;
    if (x>=kDamageAddHit.x && x<kDamageAddHit.x+kDamageAddHit.w) return 1;
    return 0;
}
constexpr bool isDamageSwipeRegion(int y) { return y>=185 && y<=249; }
constexpr int damageDragOffset(int dx,int page,int pages) {
    if ((dx<0 && page>=pages-1) || (dx>0 && page<=0)) return 0;
    return dx < -kDamageTravel ? -kDamageTravel :
           dx > kDamageTravel ? kDamageTravel : dx;
}
constexpr int damageReleasePage(int dx,int page,int pages) {
    const int offset=damageDragOffset(dx,page,pages);
    return offset<=-kDamageCommitThreshold ? page+1 :
           offset>=kDamageCommitThreshold ? page-1 : page;
}
// A deliberate upward swipe from the bottom third opens the main menu.
// Horizontal carousel gestures and small tap movements remain independent.
constexpr bool isMainMenuSwipe(int startY,int dx,int dy) {
    const int horizontal=dx<0?-dx:dx;
    return startY>=250 && dy<=-55 && horizontal*13<=(-dy)*10;
}
// Menu swipes select a neighboring deck on release. Require a clear
// horizontal gesture, and wrap exactly like a completed dial detent.
constexpr int menuSwipeDirection(int dx,int dy) {
    const int horizontal=dx<0?-dx:dx;
    const int vertical=dy<0?-dy:dy;
    return horizontal>42 && horizontal*10>vertical*13 ?
           (dx<0?1:-1):0;
}
constexpr bool menuTapGesture(int dx,int dy,int maxX,int maxY) {
    return dx>-28 && dx<28 && dy>-28 && dy<28 && maxX<28 && maxY<28;
}
constexpr int nextMenuDeck(int index,int direction,int count) {
    return count>1 && direction!=0 ? (index+direction+count)%count:index;
}
constexpr int kCarouselTravel=188;
constexpr int kCarouselLeft=59,kCarouselRight=240;
constexpr int kCarouselTop=264,kCarouselBottom=295;
constexpr bool contains(const Rect &r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
constexpr int cornerRadiusSquared(int x,int y) {
    const int dx=x-kCenter,dy=y-kCenter;
    return dx*dx+dy*dy;
}
constexpr bool safelyInside(const Rect &r,int radius=kInnerSafeRadius) {
    const int R=radius*radius;
    return cornerRadiusSquared(r.x,r.y)<=R &&
           cornerRadiusSquared(r.x+r.w,r.y)<=R &&
           cornerRadiusSquared(r.x,r.y+r.h)<=R &&
           cornerRadiusSquared(r.x+r.w,r.y+r.h)<=R;
}
static_assert(safelyInside(kGameTimer),"Timer clips the round screen");
static_assert(kGameTimer.y+kGameTimer.h<=kDelta.y,"Timer overlaps change badge");
static_assert(safelyInside(kDelta),"Change badge clips the round screen");
static_assert(safelyInside(kEffectsPlaque),"Effects plaque clips the round screen");
static_assert(safelyInside(kBatteryPlaque),"Battery plaque clips the round screen");
static_assert(kDelta.y+kDelta.h<=55,"Change badge overlaps SYNC ART");
static_assert(safelyInside(kOptionalLeft),"Left optional counter clips the round screen");
static_assert(safelyInside(kOptionalRight),"Right optional counter clips the round screen");
static_assert(safelyInside(kEditButton),"Pencil Edit button clips the round screen");
}
