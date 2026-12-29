#pragma once
#include "hq_h1.h"

namespace hq_trial {
// 1.3528, per-frame decision. Retain the object and 0x261 checks.
constexpr uint32_t rva = 0x8a7d1;
constexpr uint8_t stock[] = {
    0x48,0x83,0x3d,0x47,0x50,0xe1,0x02,0x00,0x75,0x22,
    0x80,0x3d,0x50,0x7f,0xa9,0x02,0x00,0x75,0x19,
    0x81,0x3d,0x5a,0x7f,0xa9,0x02,0x61,0x02,0x00,0x00,0x74,0x0d,
    0x8b,0x05,0xb6,0x7f,0xa9,0x02,0xc1,0xe8,0x02,0x24,0x01,0x74,0x0c,
    0x40,0x32,0xf6,0xb8,0x01,0x00,0x00,0x00,0x89,0x44,0x24,0x3c
};
constexpr int branch = 0x8a7e3 - rva, mask = 0x8a7fa - rva;
static_assert(stock[branch] == 0x19 && stock[mask] == 1, "wrong H1 operands");

inline bool Eligible(const hq_h1::State& s, bool a30Ready = false) {
    return s.ok && s.gfxValid && s.playerCount == 1 && s.isClient < 0 && !s.netState && !s.session &&
        !s.splitScreen && !s.gfxObject && s.gfxMapValue == 13 &&
        s.gfxForceByte == 1 && (s.gfxMapFlags == 7 || (a30Ready && s.gfxMapFlags == 0));
}

// F3 prepares packages only. F8 releases the graphics lock; Tab remains native.
inline bool LateStart(const hq_h1::State& s,bool prepared,bool workshop,bool pressed) {
    return pressed && prepared && workshop && Eligible(s,true) && s.gfxMapFlags==7 &&
        s.tick>0 && s.gfxShown==0 && s.gfxWanted==0;
}

inline bool FrameStart(const hq_h1::State& s,bool packages,bool rebuilt){
    return packages && rebuilt && Eligible(s,true) && s.gfxMapFlags==0 &&
        s.tick>0 && s.gfxShown==0 && s.gfxWanted==0;
}
// Local A30 only. The same rebuilt file can also exist in the Workshop campaign.
inline bool LocalA30(const uint32_t (&id)[4]){
    constexpr uint32_t expected[]={0x28f390f5,0x49b9668a,0xed01ac8e,0x02761c3b};
    return !memcmp(id,expected,sizeof(expected));
}
// Only release the existing gates before the first simulation tick.
// Do not force any graphics or music preference.
inline bool IntroStart(const hq_h1::State& s,bool localWithPackages,bool confirmed){
    return localWithPackages && confirmed && s.tick==0 && s.gfxMapFlags==0 && Eligible(s,true);
}
struct Early {
    bool attempted;
    bool Start(bool enabled, bool eligible, bool manual) {
        if (!eligible || attempted) return false;
        attempted = true;
        return enabled && !manual;
    }
};

// Each edit changes one operand, never instruction length. Install the mask
// first so that the byte check keeps Classic active until both are ready.
template<class Write>
bool Switch(uint8_t* code, bool enable, Write write) {
    uint8_t expected[sizeof(stock)];
    memcpy(expected, stock, sizeof(stock));
    if (!enable) expected[branch] = expected[mask] = 0;
    if (memcmp(code, expected, sizeof(stock))) return false;
    const int first = enable ? mask : branch, second = enable ? branch : mask;
    const uint8_t a = enable ? 0 : stock[first], b = enable ? 0 : stock[second];
    if (!write(code + first, expected[first], a, "H1 gfx first operand")) return false;
    if (write(code + second, expected[second], b, "H1 gfx second operand")) return true;
    write(code + first, a, expected[first], "H1 gfx rollback");
    return false;
}

// Two candidate object paths. Follow the normal path only past the force
// byte and bit 2; retain the object pointer and version checks. CMP u8,0
// never sets carry, so JB here falls through for both values of the byte.
struct ObjectSite { uint32_t offset; uint8_t bytes[46]; };
constexpr ObjectSite sites[] = {
    {0x7633a, {0x80,0x3d,0xf1,0xc3,0xaa,2,0,0x0f,0x85,0x3a,0x15,0,0,
        0x81,0x3d,0xf7,0xc3,0xaa,2,0x61,2,0,0,0x0f,0x84,0x2a,0x15,0,0,
        0x8b,5,0x4f,0xc4,0xaa,2,0xc1,0xe8,2,0x24,1,0x0f,0x85,0x19,0x15,0,0}},
    {0x7ac9e, {0x80,0x3d,0x8d,0x7a,0xaa,2,0,0x0f,0x85,0x17,6,0,0,
        0x81,0x3d,0x93,0x7a,0xaa,2,0x61,2,0,0,0x0f,0x84,7,6,0,0,
        0x8b,5,0xeb,0x7a,0xaa,2,0xc1,0xe8,2,0x24,1,0x0f,0x85,0xf6,5,0,0}}
};
template<class Write>
bool SwitchAll(uint8_t* base, bool enable, bool objects, Write write, bool byteOnly=false) {
    if (byteOnly && !objects) {
        // gfx16.1: leave both object paths and the map flag check intact.
        uint8_t expected[sizeof(stock)];
        memcpy(expected,stock,sizeof(stock));
        if(!enable) expected[branch]=0;
        if(memcmp(base+rva,expected,sizeof(stock))) return false;
        return write(base+rva+branch,expected[branch],enable?0:stock[branch],"H1 gfx16.1 frame");
    }
    if (!objects) return Switch(base + rva, enable, write);
    struct Edit { uint8_t* ptr; uint8_t oldValue, newValue; };
    Edit edits[6];
    int n = 0;
    for (auto& site : sites) {
        uint8_t* p = base + site.offset;
        uint8_t expected[sizeof(site.bytes)];
        memcpy(expected, site.bytes, sizeof(expected));
        if (!enable) { expected[8] = 0x82; if(!byteOnly) expected[39] = 0; }
        if (memcmp(p, expected, sizeof(expected))) return false;
        if(!byteOnly) edits[n++] = {p+39, 1, 0};
        edits[n++] = {p+8, 0x85, 0x82};
    }
    uint8_t expected[sizeof(stock)];
    memcpy(expected, stock, sizeof(stock));
    if (!enable) { expected[branch]=0; if(!byteOnly) expected[mask]=0; }
    if (memcmp(base + rva, expected, sizeof(stock))) return false;
    if(!byteOnly) edits[n++] = {base+rva+mask, 1, 0};
    edits[n++] = {base+rva+branch, 0x19, 0};
    auto apply = [&](int i, bool undo) {
        auto& e = edits[enable ? i : n-1-i];
        bool forward = enable != undo;
        return write(e.ptr, forward ? e.oldValue : e.newValue,
                     forward ? e.newValue : e.oldValue, undo ? "H1 gfx8 rollback" : "H1 gfx8");
    };
    for (int i = 0; i < n; ++i) {
        if (apply(i, false)) continue;
        while (i > 0) apply(--i, true);
        return false;
    }
    return true;
}
}
