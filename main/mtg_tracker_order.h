#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>

namespace mtg_tracker_order {
// Configured trackers appear in desktop order. Game-added trackers follow
// in their original relative order. Values and hidden states are not altered.
template<class Counter,class Definition>
void apply(std::vector<Counter> &active,const std::vector<Definition> &defaults) {
    auto rank=[&](const Counter &counter) {
        for(std::size_t i=0;i<defaults.size();++i)
            if(defaults[i].id==counter.id) return i;
        return defaults.size();
    };
    std::stable_sort(active.begin(),active.end(),
        [&](const Counter &a,const Counter &b){return rank(a)<rank(b);});
}
template<class Counter,class Definition,class ValueFor>
void reset(std::vector<Counter> &active,std::vector<Counter> &hidden,
           const std::vector<Definition> &defaults,std::size_t limit,ValueFor valueFor) {
    active.clear();
    hidden.clear();
    for(const auto &def:defaults) {
        if(active.size()>=limit) break;
        if(std::any_of(active.begin(),active.end(),
                [&](const Counter &c){return c.id==def.id;})) continue;
        active.push_back({def.id,def.label,valueFor(def.id),false});
    }
}
}
