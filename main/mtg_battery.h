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
// Provisional board-specific voltage estimate, not a fuel gauge.
// USB supply is reported to exceed 4.35 V; never interpret it as full.
constexpr int kUnknown=-1,kUsb=-2;
constexpr int estimatePercent(int mv) {
    if(mv>=4350 && mv<=5500) return kUsb;
    if(mv<3000 || mv>4250) return kUnknown;
    constexpr int volts[]={3300,3500,3600,3700,3800,3900,4000,4100,4200};
    constexpr int pct[]={0,5,15,30,50,65,80,90,100};
    if(mv<=volts[0]) return 0;
    if(mv>=volts[8]) return 100;
    for(int i=1;i<9;++i) if(mv<=volts[i])
        return pct[i-1]+((mv-volts[i-1])*(pct[i]-pct[i-1])+
            (volts[i]-volts[i-1])/2)/(volts[i]-volts[i-1]);
    return kUnknown;
}

// Display-only discharge filter. The raw calibrated history is untouched.
// Observe one reading every five seconds. Seed from three valid battery
// readings, then use a rolling median of five. A brief load sag cannot
// permanently lower the display; a sustained sag can. During an unplugged
// session the estimate never rises just because the load relaxes.
struct DischargeFilter {
    int displayed=kUnknown;
    int window[5]{};
    unsigned count=0,next=0,dropTicks=0,usbTicks=0,invalidTicks=0;
    void clearWindow() {
        count=next=dropTicks=0;
    }
    int observe(int mv) {
        const int estimate=estimatePercent(mv);
        if(estimate==kUsb) {
            invalidTicks=0;
            // Require confirmation before abandoning an established
            // discharge session. One high spike must not reset it.
            if(displayed==kUsb || (!count && displayed==kUnknown) || ++usbTicks>=2) {
                displayed=kUsb;
                clearWindow();
                usbTicks=0;
            }
            return displayed;
        }
        usbTicks=0;
        if(estimate==kUnknown) {
            // Keep the last estimate through at most two missed readings.
            if(++invalidTicks>=3) {
                displayed=kUnknown;
                clearWindow();
                invalidTicks=3;
            }
            return displayed;
        }
        invalidTicks=0;
        if(displayed==kUsb) {
            displayed=kUnknown;
            clearWindow();
        }
        window[next]=estimate;
        next=(next+1)%5;
        if(count<5) ++count;
        if(count<3) return displayed;
        int sorted[5]{};
        for(unsigned i=0;i<count;++i) {
            int j=static_cast<int>(i);
            while(j>0 && sorted[j-1]>window[i]) {
                sorted[j]=sorted[j-1];
                --j;
            }
            sorted[j]=window[i];
        }
        const int target=sorted[(count-1)/2];
        if(displayed==kUnknown) {
            displayed=target;
            dropTicks=0;
        } else if(target<=10 && target<displayed) {
            // Don't conceal a sustained low-battery indication behind
            // the normal rate limit.
            displayed=target;
            dropTicks=0;
        } else if(target<=displayed-2) {
            if(++dropTicks>=3) {
                --displayed;
                dropTicks=0;
            }
        } else {
            dropTicks=0;
        }
        return displayed;
    }
};

// Keep the diagnostic history in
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
int mtg_battery_status();
std::size_t mtg_battery_snapshot(mtg_battery::Sample *out,std::size_t limit);
