#pragma once
#include <cstdint>

// Transient net change, never persisted with a saved game. Times are
// monotonic microseconds; each actual value change restarts the window.
namespace mtg_delta {
constexpr int64_t kTimeoutUs=1500000;
struct Key {
    int kind=-1;
    int index=-1; // Individual opponent or optional tracker, not page/slot.
    constexpr bool operator==(const Key &other) const {
        return kind==other.kind && index==other.index;
    }
};
struct Burst {
    Key key{};
    int net=0;
    int64_t deadlineUs=0;
    bool active() const { return deadlineUs!=0; }
    void clear() { net=0; deadlineUs=0; }
    void select(Key selected) {
        if (!(key==selected)) { clear(); key=selected; }
    }
    bool expire(int64_t now) {
        if (active() && now>=deadlineUs) { clear(); return true; }
        return false;
    }
    void record(Key selected,int actualChange,int64_t now) {
        select(selected);
        expire(now);
        if (!actualChange) return; // Limits must not invent adjustments.
        net+=actualChange;
        deadlineUs=now+kTimeoutUs;
    }
};
}
