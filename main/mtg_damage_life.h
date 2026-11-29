#pragma once
#include <algorithm>
#include <cstdint>
namespace mtg_damage_life {
struct Adjustment {int damage,life;};
// Link only an intentional adjustment to one opponent's damage counter.
// Loading/resetting a game or adding/removing an opponent is not damage.
constexpr Adjustment adjust(int damage,int life,int direction) {
    const int next=static_cast<int>(std::clamp<int64_t>(int64_t(damage)+direction,0,999));
    const int delta=next-damage;
    return {next,static_cast<int>(std::clamp<int64_t>(int64_t(life)-delta,-999,9999))};
}
}
