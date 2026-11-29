#include "mtg_tracker_order.h"
#include <cassert>
#include <string>
struct Def { std::string id,label; };
struct Counter { std::string id,label; int value; bool temporary; };
int main() {
    const std::vector<Def> defs={{"experience","Experience"},{"poison","Poison"},{"custom-x","Custom"}};
    std::vector<Counter> active={{"poison","Poison",8,false},{"extra","Extra",19,true},{"experience","Experience",4,false},{"extra2","Extra 2",6,true}};
    std::vector<Counter> hidden={{"custom-x","Custom",17,false}};
    mtg_tracker_order::apply(active,defs);
    assert(active[0].id=="experience" && active[0].value==4);
    assert(active[1].id=="poison" && active[1].value==8);
    assert(active[2].id=="extra" && active[3].id=="extra2");
    assert(hidden[0].value==17);
    mtg_tracker_order::reset(active,hidden,defs,24,[](const std::string &id){return id=="experience"?2:0;});
    assert(hidden.empty() && active.size()==3);
    assert(active[0].id=="experience" && active[0].value==2);
    assert(active[1].id=="poison" && active[1].value==0);
    assert(active[2].id=="custom-x" && active[2].value==0);
    for(const auto &c:active) assert(!c.temporary);
    mtg_tracker_order::reset(active,hidden,std::vector<Def>{},24,[](const std::string &){return 0;});
    assert(active.empty() && hidden.empty());
}
