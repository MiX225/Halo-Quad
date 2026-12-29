#pragma once
#include "hq_h1.h"

// Read-only snapshots around known graphics settings. Log only boolean candidates;
// their meaning is unknown until compared across controlled menu selections.
namespace hq_matrix {
inline void Bits(hq_h1::ReadFn rd,uint64_t p,uint64_t& valid,uint64_t& ones) {
    valid=ones=0;
    uint8_t bytes[64]={};
    if(!p || !rd((const void*)p,bytes,sizeof(bytes))) return;
    for(unsigned i=0;i<64;i++){
        if(bytes[i]<=1) valid|=1ULL<<i;
        if(bytes[i]==1) ones|=1ULL<<i;
    }
}
struct Trace {
    bool seen,held,previousTrial;
    int shown,wanted,request;
    unsigned markers;
    uint64_t next;
    void Poll(hq_h1::ReadFn rd,hq_h1::LogFn log,uint64_t base,uint64_t ptr,int raw,
              const hq_h1::State& s,uint64_t now,bool tab,bool marker,bool active,unsigned run){
        const bool edge=tab&&!held;
        held=tab;
        const bool changed=!seen || active!=previousTrial || shown!=s.gfxShown || wanted!=s.gfxWanted || raw!=request;
        if(!marker && !edge && !changed && now<next) return;
        next=now+2000;
        seen=true; previousTrial=active; shown=s.gfxShown; wanted=s.gfxWanted; request=raw;
        if(marker) ++markers;
        uint64_t av,ao,bv,bo;
        Bits(rd,raw<0?0:ptr,av,ao);
        Bits(rd,base+H1_GFX_SHOWN,bv,bo);
        log("halo1 matrix: run=%u reason=%s mark=%u tick=%d trial=%d tab=%d pre=%d shown=%d want=%d flags=%x req01=%016llx/%016llx gfx01=%016llx/%016llx",
            run,marker?"F9":edge?"Tab":changed?"change":"sample",markers,s.tick,(int)active,(int)tab,
            request,shown,wanted,(unsigned)s.gfxMapFlags,ao,av,bo,bv);
    }
};
}
