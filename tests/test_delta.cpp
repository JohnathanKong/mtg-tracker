#include "mtg_delta.h"
#include <cassert>

int main() {
    using namespace mtg_delta;
    Burst b;
    constexpr Key life{0,-1},casts{4,-1},p1{7,0},p2{7,1},t1{6,0},t2{6,1};
    assert(!b.active());
    b.record(life,-1,100);
    assert(b.active() && b.net==-1 && b.deadlineUs==3000100);
    b.record(life,-2,1000100);
    assert(b.net==-3 && b.deadlineUs==4000100);
    b.record(life,1,2000100);
    assert(b.net==-2 && b.deadlineUs==5000100);
    assert(!b.expire(5000099));
    b.record(life,0,5000099);
    assert(b.deadlineUs==5000100 && b.net==-2);
    assert(b.expire(5000100) && !b.active() && b.net==0);
    b.record(life,5,6000000);
    b.record(life,-2,6100000);
    assert(b.net==3);
    b.record(life,-3,6200000);
    assert(b.active() && b.net==0);
    b.select(life);
    assert(b.active());
    b.select(casts);
    assert(!b.active() && b.net==0);
    b.record(casts,1,6300000);
    assert(b.net==1);
    b.record(p1,3,6400000);
    assert(b.net==3);
    b.select(p2);
    assert(!b.active());
    b.record(p2,2,6500000);
    assert(b.net==2);
    b.select(t1);
    assert(!b.active());
    b.record(t1,4,6600000);
    b.select(t2);
    assert(!b.active());
    b.record(t2,1,6700000);
    b.record(t2,2,9700000); // Exact expiry starts a new burst.
    assert(b.net==2 && b.deadlineUs==12700000);
    b.clear(); // Deck changes and leaving dashboard.
    assert(!b.active() && b.net==0);
}
