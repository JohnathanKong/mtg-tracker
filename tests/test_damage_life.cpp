#include "mtg_damage_life.h"
#include <cassert>
int main() {
    using mtg_damage_life::adjust;
    auto a=adjust(0,40,5);assert(a.damage==5 && a.life==35);
    a=adjust(a.damage,a.life,-2);assert(a.damage==3 && a.life==37);
    auto b=adjust(0,a.life,7);assert(b.damage==7 && b.life==30);
    a=adjust(a.damage,b.life,-50);assert(a.damage==0 && a.life==33);
    a=adjust(0,33,-1);assert(a.damage==0 && a.life==33);
    a=adjust(998,40,5);assert(a.damage==999 && a.life==39);
    a=adjust(999,39,1);assert(a.damage==999 && a.life==39);
    a=adjust(1,0,1);assert(a.damage==2 && a.life==-1);
    a=adjust(0,-999,1);assert(a.damage==1 && a.life==-999);
    a=adjust(1,9999,-1);assert(a.damage==0 && a.life==9999);
}
