#pragma once
#include <cstddef>
#include <cstdint>

namespace mtg_battery {
constexpr unsigned kIntervalMs=5000;
constexpr std::size_t kCapacity=360; // 30 minutes at one sample per 5 seconds.
struct Sample {
    uint32_t uptimeSec=0;
    int raw=-1;      // 12-bit ADC1 reading, -1 on read failure.
    int pinMv=-1;    // Calibrated GPIO1 voltage, -1 when unavailable.
    int senseMv=-1;  // Estimated voltage BEFORE the 1:2 divider, not confirmed VBAT.
};
constexpr int dividerInputMv(int pinMv) { return pinMv<0 ? -1 : pinMv*2; }

// The game view remains independent of this diagnostic. Keep the data in
// RAM, not flash, and return oldest-to-newest even after ring wrap.
template<std::size_t Capacity> struct History {
    static_assert(Capacity>0,"History needs at least one sample");
    Sample items[Capacity]{};
    std::size_t next=0,count=0;
    void push(const Sample &s) {
        items[next]=s;
        next=(next+1)%Capacity;
        if(count<Capacity) ++count;
    }
    std::size_t snapshot(Sample *out,std::size_t limit) const {
        const std::size_t n=count<limit?count:limit;
        const std::size_t first=(next+Capacity-n)%Capacity;
        for(std::size_t i=0;i<n;++i) out[i]=items[(first+i)%Capacity];
        return n;
    }
};
}
void mtg_battery_start();
std::size_t mtg_battery_snapshot(mtg_battery::Sample *out,std::size_t limit);
