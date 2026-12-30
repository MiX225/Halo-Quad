#pragma once
#include <stdint.h>
#include <string.h>

// The MCC 1.3528 player and Havok arrays are relocatable. Resolve both from
// the current game state every time, including after checkpoint restores.
namespace h2contact {
constexpr uint32_t components = 0x1648940;
struct Check { unsigned rva; uint8_t bytes[8]; };
static const Check checks[] = {
    {0x795ec7,{0x83,0x7a,0x3c,1,0x48,0x8b,0xf2,0x48}},
    {0x795eff,{0x41,0x83,0x78,0x2c,1,0x75,6,0x49}},
    {0x795f2c,{0x83,0x79,0x2c,1,0x75,4,0x48,0x8b}},
    {0x7119cd,{0x48,0x89,5,0x6c,0x6f,0xf3,0,0x48}},
    {0x7119f6,{0x81,0x38,1,0x20,0,0,0x74,0x11}},
    {0x69e2dd,{0x8b,0x43,0x2c,0x3b,0xc6,0x0f,0x84,0x97}},
    {0x8b98a4,{0x45,0x8b,0,0x41,0xb9,0x20,0,0}},
    {0x8b96fe,{0x41,0xb8,0x20,0,0,0,0x48,0x8b}}
};
template<class T> inline T get(const uint8_t* p, size_t offset) {
    T value;
    memcpy(&value,p+offset,sizeof(value));
    return value;
}
using Ptr = const uint8_t*;
inline Ptr element(Ptr array, unsigned index, unsigned capacity, unsigned stride) {
    if (!array || index>=capacity || get<unsigned>(array,0x20)!=capacity ||
        get<unsigned>(array,0x24)!=stride) return nullptr;
    auto rel=get<int64_t>(array,0x48), mask=get<int64_t>(array,0x50);
    if (!rel || !mask || !(array[mask+index/8] & (1u<<(index%8)))) return nullptr;
    return array+rel+index*stride;
}
inline uint32_t object(Ptr body, Ptr table) {
    for (int depth=0; body && depth<12; ++depth) {
        Ptr parent=get<Ptr>(body,0x18);
        if (parent) { body=parent; continue; }
        if (get<int>(body,0x2c)!=1) break;
        Ptr entity=get<Ptr>(body,0x38);
        if (!entity) break;
        Ptr props=get<Ptr>(entity,0x58);
        int n=get<int>(entity,0x60);
        if (!props || n<=0 || n>128) break;
        for (int i=0;i<n;++i,props+=16) {
            if (get<unsigned>(props,0)!=0x2001) continue;
            uint32_t id=get<uint32_t>(props,8);
            Ptr c=element(table,id&0xffff,512,0xc0);
            if (c && get<uint16_t>(c,0)==(id>>16)) return get<uint32_t>(c,8);
            break;
        }
        break;
    }
    return UINT32_MAX;
}
inline bool pair(Ptr event, Ptr table, Ptr players, unsigned* slots=nullptr) {
    if (!event || get<int>(event,0x3c)!=0) return false;
    const auto a=object(get<Ptr>(event,0x10),table);
    if (a==UINT32_MAX) return false;
    const auto b=object(get<Ptr>(event,0x18),table);
    if (b==UINT32_MAX || a==b) return false;
    unsigned match=0, matchedSlots=0;
    for (unsigned i=0;i<16;++i) {
        Ptr player=element(players,i,16,0x224);
        if (!player) continue;
        auto unit=get<uint32_t>(player,0x2c);
        if (unit==a) match|=1;
        if (unit==b) match|=2;
        if (unit==a || unit==b) matchedSlots |= 1u<<i;
        if (match==3) {
            if (slots) *slots=matchedSlots;
            return true;
        }
    }
    return false;
}

// Only the synchronous update serializer sees the tag. myNumber is an
// unvalidated 32-bit field, distinct from the simulation snapshot number.
// Leave sentinel values alone and preserve the original message in memory.
constexpr uint32_t tag=0xd0000000u, mask=0xf0000000u;
inline bool mark(uint32_t& number) {
    if (number & mask) return false;
    number |= tag;
    return true;
}
inline bool unmark(uint32_t& number) {
    if ((number & mask)!=tag) return false;
    number &= ~mask;
    return true;
}
}
