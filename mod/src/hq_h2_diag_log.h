#include "hq_h2_diag.h"
static SRWLOCK g_diagLock=SRWLOCK_INIT;
static h2diag::State g_diag;
static unsigned g_diagEpoch, g_diagPhase;
static ULONGLONG g_diagSince;
static LARGE_INTEGER g_diagFreq;

static void DiagReset() {
    AcquireSRWLockExclusive(&g_diagLock);
    memset(&g_diag,0,sizeof(g_diag));
    ++g_diagEpoch;
    g_diagSince=NowMs();
    ReleaseSRWLockExclusive(&g_diagLock);
}
static unsigned DiagClock() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    const auto f=g_diagFreq.QuadPart;
    return f ? (unsigned)((q.QuadPart/f)*1000+(q.QuadPart%f)*1000/f) : GetTickCount();
}
static void DiagObserve(int stream, int observer, const void* data, unsigned size) {
    if(!g_optNetLog || !data) return;
    const unsigned off=stream==h2diag::push ? 0 : HQ_XB_MSG_NUMBER;
    unsigned tick;
    if(size<off+4 || !Rd((const uint8_t*)data+off,&tick,4)) return;
    AcquireSRWLockExclusive(&g_diagLock);
    if(stream<0) stream=g_diag.Peer(observer);
    if(stream>=0) {
        g_diag.streams[stream].Add(tick,DiagClock());
    }
    ReleaseSRWLockExclusive(&g_diagLock);
}
static void DiagSummary() {
    h2diag::Sample rows[h2diag::count];
    int ids[h2diag::peers];
    AcquireSRWLockExclusive(&g_diagLock);
    const auto now=NowMs();
    const auto elapsed=now-g_diagSince;
    g_diagSince=now;
    const unsigned epoch=g_diagEpoch, links=g_diag.links, skipped=g_diag.skipped;
    g_diag.links=g_diag.skipped=0;
    memcpy(ids,g_diag.observer,sizeof(ids));
    unsigned idle[h2diag::count]={};
    const unsigned stamp=DiagClock();
    for(int i=0;i<h2diag::count;++i) {
        auto& stream=g_diag.streams[i];
        rows[i]=stream.Take();
        if(stream.started) idle[i]=stamp-stream.freshMs;
    }
    ReleaseSRWLockExclusive(&g_diagLock);
    if(skipped) Log("halo2 diag: observer overflow %u",skipped);
    for(int i=0;i<h2diag::count;++i) {
        const auto& r=rows[i];
        if(!r.total && (idle[i]<500 || idle[i]>30000)) continue;
        const char* stage=i<h2diag::peers ? "tx-request" : i==h2diag::decode ? "rx-decode" :
                          i==h2diag::encode ? "encode-all" : "queue-call";
        if(!r.total) {
            Log("halo2 diag idle: epoch=%u phase=%u stage=%s observer=%d no_new_ms=%u link_calls=%u",
                epoch,g_diagPhase,stage,i<h2diag::peers ? ids[i] : -1,idle[i],links);
            continue;
        }
        Log("halo2 diag: epoch=%u phase=%u ms=%llu stage=%s observer=%d total=%u new=%u repeat=%u repeat_lt10ms=%u late_new=%u last=%u max_repeat_ms=%u max_new_gap_ms=%u no_new_ms=%u link_calls=%u",
            epoch,g_diagPhase,elapsed,stage,i<h2diag::peers ? ids[i] : -1,r.total,r.fresh,r.repeats,
            r.shortGap,r.reordered,r.last,r.maxGap,r.maxFreshGap,idle[i],links);
    }
}
