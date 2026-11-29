#include "mtg_sprite_cache.h"
#include "mtg_menu_slide.h"
#include <cassert>
int main() {
    using namespace mtg_sprite_cache;
    Pixel p{};
    over(p,255,0,0,0);assert(p.a==0);
    over(p,255,0,0,128);assert(p.r==255 && p.a==128 && p.g==0);
    over(p,0,0,255,128);assert(p.a==192 && p.r>=84 && p.r<=86 && p.b>=169 && p.b<=171);
    over(p,20,40,60,255);assert(p.r==20 && p.g==40 && p.b==60 && p.a==255);
    over(p,200,0,0,128);assert(p.r>=109 && p.r<=111 && p.a==255);
    const auto v=visible(40,260,88,32,{59,264,241,296});
    assert(v.left==59 && v.top==264 && v.right==128 && v.bottom==292);
    const auto e=visible(36,95,269,28,{36,116,305,266});
    assert(e.top==116 && e.bottom==123);
    const auto outside=visible(-100,264,88,32,{59,264,241,296});
    assert(outside.right<=outside.left);
    assert(mtg_menu_slide::progress(-10)==0);
    assert(mtg_menu_slide::progress(90000)==0.5f);
    assert(mtg_menu_slide::progress(190000)==1);
    assert(mtg_menu_slide::ease(0.5f)==0.5f);
}
