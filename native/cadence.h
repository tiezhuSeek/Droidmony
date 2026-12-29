// Presentation scheduling cadence for queued SurfaceControl transactions.
#pragma once
namespace msh_display {
using Time = unsigned long long;
struct Schedule { Time target, desired, wait; };
static inline Schedule schedule(Time now, Time beat, Time period, Time last, int hz, bool async, Time displayPeriod = 0) {
    if (!beat || !period || now > beat + 1000000000ull) return {};
    if (async && hz > 0) {
        Time ideal = 1000000000ull / (unsigned)hz;
        if (displayPeriod >= 4000000ull && displayPeriod <= 25000000ull)
            period = displayPeriod;
        else if (period > ideal + ideal / 64 || period < ideal - ideal / 64)
            period = ideal;
    }
    const auto align = [&](Time t) { return beat + (t > beat ? (t - beat + period - 1) / period : 0) * period; };
    bool moving = last && now < last + period;
    Time earliest = now + (async ? period * (moving ? 33 : 44) / 32 : period * 3 / 4);
    Time target = align(earliest);
    if (async && moving && last <= now + 3 * period) {
        Time next = last + period;
        if (next < earliest) next += ((earliest - next + period - 1) / period) * period;
        Time phase = align(next - period / 2);
        Time step = period / 32;
        target = phase > next + step ? next + step : phase + step < next ? next - step : phase;
        if (target < earliest) target = earliest;
    } else if (target < last + period / 2) target += period * ((last + period / 2 - target) / period + 1);
    Time wait = 0;
    if (async) {
        if (target > now + period * 4) target = align(earliest);
        Time horizon = now + period * 5 / 2;
        if (target > horizon) wait = target - horizon;
    } else if (target > earliest + period * 3) target = earliest;
    return {target, target - period / 2, wait};
}

struct DisplayQueue {
    unsigned startup = 0;
    bool active = false;
    bool configure(bool next, bool newLayer) {
        bool changed = next != active;
        active = next;
        if (!active) startup = 0;
        else if (changed || newLayer) startup = 3;
        return changed;
    }
    Time requested(Time desired) {
        if (!active) return desired;
        if (!startup) return 0;
        if (desired) --startup;
        return desired;
    }
};
} // namespace msh_display
