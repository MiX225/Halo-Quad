#pragma once
#include "hq_h2_pace.h"
static h2pace::Table g_pace;
static SRWLOCK g_paceLock=SRWLOCK_INIT;
static unsigned g_retryMs=16, g_actionMs=8;
static bool g_bypass=false;
static volatile LONG g_paceRole;
static void PaceReset(int role=0) {
    AcquireSRWLockExclusive(&g_paceLock);
    memset(&g_pace,0,sizeof(g_pace));
    InterlockedExchange(&g_paceRole,role);
    ReleaseSRWLockExclusive(&g_paceLock);
}
static void PaceToggle() {
    AcquireSRWLockExclusive(&g_paceLock);
    const bool bypass=g_bypass=!g_bypass;
    memset(&g_pace,0,sizeof(g_pace));
    ReleaseSRWLockExclusive(&g_paceLock);
    Log("halo2 pace: Ctrl+F10 local bypass=%d",(int)bypass);
}
static bool PaceSkip(void* session,int observer,int type,unsigned size,const void* data) {
    const LONG role=g_paceRole;
    const bool host=role==1 && type==H2_SYNCHRONOUS_UPDATE && size==0x1450;
    const bool guest=role==2 && type==H2_SYNCHRONOUS_ACTIONS && size==sizeof(h2pace::Action);
    if(!(host || guest) || !session || !data || observer<0 || observer>=0x400) return false;
    unsigned head[3]={};
    h2pace::Action a;
    if(host) {
        if(!Rd(data,head,sizeof(head))) return false;
    } else if(!Rd(data,&a,sizeof(a))) return false;
    AcquireSRWLockExclusive(&g_paceLock);
    bool skip=false;
    auto* p=role==g_paceRole ? g_pace.Find((uintptr_t)session,observer) : nullptr;
    if(p) {
        ++p->requests;
        if(!g_bypass) {
            if(host && g_retryMs)
                skip=p->history[head[0]%256].Skip(head[0],head[2],DiagClock(),g_retryMs);
            if(guest && g_actionMs)
                skip=p->client.Skip(a,DiagClock(),g_actionMs);
        }
        if(skip) ++p->skipped;
    }
    ReleaseSRWLockExclusive(&g_paceLock);
    return skip;
}
static void PaceSummary() {
    struct Row { int id; unsigned requests,skipped; } rows[16];
    AcquireSRWLockExclusive(&g_paceLock);
    unsigned used=g_pace.used,limit=g_bypass?0:(g_paceRole==1?g_retryMs:g_actionMs);
    const LONG role=g_paceRole;
    for(unsigned i=0;i<used;++i) {
        auto& p=g_pace.peers[i];
        rows[i]={p.observer,p.requests,p.skipped};
        p.requests=p.skipped=0;
    }
    ReleaseSRWLockExclusive(&g_paceLock);
    for(unsigned i=0;i<used;++i) {
        const auto& r=rows[i];
        if(r.requests) Log("halo2 pace: %s observer=%d limit_ms=%u requests=%u skipped=%u forwarded=%u",
            role==1?"host":"client",r.id,limit,r.requests,r.skipped,r.requests-r.skipped);
    }
}
