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
// Temporary badge in the artwork only, clear of the fixed HUD and SYNC ART.
constexpr Rect kDelta{135,19,90,27};
// Flat native bar, overlaid on the untouched dashboard artwork.
constexpr Rect kStatusBar{69,53,222,25};
constexpr int kStatusArcHeight=kStatusBar.y+kStatusBar.h;
constexpr Rect kStatusPull=kStatusBar;
constexpr Rect kEffectRows[3]={{53,112,254,37},{53,153,254,37},{53,194,254,37}};
constexpr Rect kEffectDone{118,247,124,34};
constexpr bool statusPullAt(int x,int y) {
    return x>=kStatusPull.x && x<kStatusPull.x+kStatusPull.w &&
           y>=kStatusPull.y && y<kStatusPull.y+kStatusPull.h;
}
constexpr bool statusPullGesture(int x,int y,int dx,int dy) {
    return statusPullAt(x,y) && dy>=28 && (dx<0?-dx:dx)<dy;
}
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
static_assert(safelyInside(kDelta),"Change badge clips the round screen");
static_assert(safelyInside(kStatusBar),"Flat status bar clips the round screen");
static_assert(kDelta.y+kDelta.h<=kStatusBar.y,"Change badge overlaps status bar");
static_assert(safelyInside(kOptionalLeft),"Left optional counter clips the round screen");
static_assert(safelyInside(kOptionalRight),"Right optional counter clips the round screen");
static_assert(safelyInside(kEditButton),"Pencil Edit button clips the round screen");
}
