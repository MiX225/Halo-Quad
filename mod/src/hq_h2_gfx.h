#pragma once
#include "hq_h1.h"

namespace hq_h2_gfx {
// MCC 1.3528. 67bdc0 reads a qword sentinel and a byte, not two dwords.
// 515e0 caches the inverse at e21288. 511e0 copies the requested mode
// to e21280 after another check. Keep numeric values until calibrated.
struct Sample {
    uint64_t context;
    int32_t target, applied;
    uint8_t flags, gate, pending, start, mirror, inhibit;
    uint64_t iface;
    uint8_t cf58, cf34, cfD5, alt;
    // 0x520f0 sets cf58/alt; cf88 is passed by the caller at 0x4faa1.
    uint64_t cf88, scene;
    int32_t phase;
    uint8_t waitFlag;

    bool Check() const { return context == UINT64_MAX || (flags & 0x10) != 0; }
    bool Read(hq_h1::ReadFn rd, uint64_t base) {
        using hq_h1::Load;
        return base && Load(rd, base + 0xe70db0, context) &&
            Load(rd, base + 0xe70dd4, flags) && Load(rd, base + 0xe21288, gate) &&
            Load(rd, base + 0xe21278, target) && Load(rd, base + 0xe21280, applied) &&
            Load(rd, base + 0xe2127c, pending) && Load(rd, base + 0x1a840a0, start) &&
            Load(rd, base + 0xe70cf8, mirror) && Load(rd, base + 0x1e8ce73, inhibit) &&
            Load(rd, base + 0x1e8ce68, iface) && Load(rd, base + 0x1e8cf58, cf58) &&
            Load(rd, base + 0x1e8cf34, cf34) && Load(rd, base + 0x1e8cfd5, cfD5) &&
            Load(rd, base + 0x1a23018, alt) && Load(rd, base + 0x1e8cf88, cf88) &&
            Load(rd, base + 0x1e91218, scene) && Load(rd, base + 0x1a7ca44, phase) &&
            Load(rd, base + 0x1a7cc52, waitFlag);
    }
    bool Same(const Sample& b) const {
        return context == b.context && flags == b.flags && gate == b.gate &&
            target == b.target && applied == b.applied && pending == b.pending &&
            start == b.start && mirror == b.mirror && inhibit == b.inhibit &&
            iface == b.iface && cf58 == b.cf58 && cf34 == b.cf34 && cfD5 == b.cfD5 && alt == b.alt &&
            cf88 == b.cf88 && scene == b.scene && phase == b.phase && waitFlag == b.waitFlag;
    }
};

struct Trace {
    Sample last;
    bool seen, held, failed;
    uint64_t after, next;
    void Poll(hq_h1::ReadFn rd, hq_h1::LogFn log, uint64_t base, uint64_t ms, bool tab) {
        Sample s = {};
        const bool press = tab && !held;
        held = tab;
        if (!s.Read(rd, base)) {
            if (!failed || press) log("halo2 gfx: unavailable tab=%d", (int)press);
            failed = true;
            seen = false;
            return;
        }
        failed = false;
        const bool changed = seen && !s.Same(last);
        const bool due = after && ms >= after;
        if (seen && !changed && !press && !due && ms < next) return;
        if (due) after = 0;
        if (press) after = ms + 1500;
        log("halo2 gfx: %s tab=%d after=%d ctx=%016llx flags=0x%02x bit10=%d check=%d gate=%d"
            " target=%d applied=%d mirror=%d pending=%d startBit=%d ce73=%d"
            " iface=%d cf58=%d cf34=%d cfd5=%d alt=%d cf88=%d obj1218=%d phase=%d wait=%d",
            !seen ? "initial" : changed ? "change" : "sample", (int)press, (int)due,
            (unsigned long long)s.context, (unsigned)s.flags, !!(s.flags & 16), (int)s.Check(),
            s.gate, s.target, s.applied, s.mirror, s.pending, s.start & 1, s.inhibit,
            (int)(s.iface != 0), s.cf58, s.cf34, s.cfD5, s.alt,
            (int)(s.cf88 != 0), (int)(s.scene != 0), s.phase, s.waitFlag);
        last = s;
        seen = true;
        next = ms + 5000;
    }
};
}
