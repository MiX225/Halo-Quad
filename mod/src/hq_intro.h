#pragma once
#include "hq_a30.h"

// gfx11, solo only. A30 Workshop fe74d899. The track is a looping_sound
// reference to a sound permutation chain. Leave timing and raw data intact.
namespace hq_intro {
constexpr uint32_t normal=0x3f800000, quiet=0x3727c5ac; // 1.0 -> 0.00001
constexpr uint32_t offsets[]={0x9b827c,0x9b7eac};
constexpr uint32_t ids[]={0xec830b0f,0xec810b0d};
constexpr uint32_t gain=84+4;
inline bool Swap(uint64_t address,uint32_t expected,uint32_t replacement) {
    if(address&3) return false;
    __try {
        return (uint32_t)InterlockedCompareExchange((volatile LONG*)(uintptr_t)address,
            (LONG)replacement,(LONG)expected)==expected;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
inline uint64_t Resolve(hq_h1::ReadFn rd,uint64_t base,unsigned count) {
    using namespace hq_a30;
    using hq_h1::Load;
    if(count<1 || count>2) return 0;
    Sample s;
    s.Read(rd,base);
    if(!s.valid || s.bytes!=195561369 || s.crc!=0xfe74d899 || s.count!=4 ||
       memcmp(s.xyz,workshop,sizeof(workshop))) return 0;
    uint64_t origin=0,data=0,sc=0;
    if(!Load(rd,base+tagOrigin,origin) || origin>0x5004ab48 ||
       !Load(rd,base+tagBase,data) || !data || !Load(rd,base+scenario,sc)) return 0;
    if(sc!=data+(0x5004ab48-origin) || sc<0x4ab48) return 0;
    const auto tags=sc-0x4ab48;
    for(unsigned i=0;i<count;++i){
        uint32_t n=0,p=0,kind=0,id=0;
        auto d=tags+offsets[i];
        if(!Load(rd,d+60,n) || n!=1 || !Load(rd,d+64,p) || p!=0x50000000+offsets[i]+84 ||
           !Load(rd,d+84+64,kind) || kind!=0x736e6421 || !Load(rd,d+84+76,id) || id!=ids[i]) return 0;
    }
    return tags;
}
struct Trial {
    uint64_t owner;
    unsigned mask;
    bool Apply(hq_h1::ReadFn rd,uint64_t base,unsigned count,hq_h1::LogFn log){
        if(mask) return false;
        const auto tags=Resolve(rd,base,count);
        if(!tags) return false;
        for(unsigned i=0;i<count;++i){
            uint32_t bits=0;
            if(!hq_h1::Load(rd,tags+offsets[i]+gain,bits) || bits!=normal) return false;
        }
        owner=tags;
        for(unsigned i=0;i<count;++i){
            if(!Swap(tags+offsets[i]+gain,normal,quiet)){
                Restore(rd,base,log);
                return false;
            }
            mask|=1u<<i;
        }
        return true;
    }
    void Restore(hq_h1::ReadFn rd,uint64_t base,hq_h1::LogFn log){
        if(!mask) return;
        const auto tags=Resolve(rd,base,(mask&2)?2:1);
        if(tags && tags==owner){
            for(unsigned i=0;i<2;++i) if((mask&(1u<<i)) && Swap(tags+offsets[i]+gain,quiet,normal))
                mask&=~(1u<<i);
        }
        log("halo1 intro: restore remaining=%u sameMap=%d",mask,(int)(tags && tags==owner));
        if(!mask) owner=0;
    }
};
}
