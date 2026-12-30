#pragma once
#include "hq_h2_contact.h"

static bool g_contactReady;
static volatile LONG g_contactRole; // 0 off, 1 campaign host, 2 campaign guest
static volatile LONG g_passPlayers, g_contactSeen, g_contactFault;
static void (*g_contactOriginal)(void*,uint8_t*);
static void (*g_updateWrite)(void*,int,const void*);
static unsigned char (*g_updateRead)(void*,int,void*);
static volatile LONG g_seenPairs[16], g_contactObserved;
static volatile LONG64 g_passNumbers[HQ_XB_SLOTS];

static void H2ContactReset() {
    InterlockedExchange(&g_contactRole,0);
    InterlockedExchange(&g_passPlayers,0);
    g_contactSeen=g_contactFault=g_contactObserved=0;
    for (auto& mask : g_seenPairs) mask=0;
    for (auto& number : g_passNumbers) InterlockedExchange64(&number,-1);
}
static void H2ContactStart(int session,unsigned count) {
    if (!g_contactReady || count<2 || count>4 || (session!=3 && session!=5)) return;
    const bool host=session==5;
    InterlockedExchange(&g_passPlayers,host && g_optH2Pass);
    InterlockedExchange(&g_contactRole,host ? 1 : 2);
    Log("halo2 collision: %s players=%u passPlayers=%d",host?"host":"guest waiting",count,(int)g_passPlayers);
}
static void H2ContactAdded(void* self,uint8_t* event) {
    if (g_passPlayers && event) {
        __try {
            using namespace h2contact;
            const auto base=(Ptr)g_engines[0].base;
            unsigned slots=0;
            auto table=get<Ptr>(base,components);
            auto players=get<Ptr>(base,kH2GamePlayers);
            if (table && players && !g_contactObserved && !InterlockedExchange(&g_contactObserved,1))
                Log("halo2 collision: contact observed arrays=%u/%u strides=%u/%u",
                    get<unsigned>(table,0x20),get<unsigned>(players,0x20),
                    get<unsigned>(table,0x24),get<unsigned>(players,0x24));
            if (pair(event,table,players,&slots)) {
                *(int*)(event+0x3c)=1; // HK_CONTACT_POINT_REJECT, just this pair
                unsigned long lo=0,hi=0;
                _BitScanForward(&lo,slots);
                _BitScanReverse(&hi,slots);
                const LONG bit=1L<<hi;
                if (!(g_seenPairs[lo]&bit) && !(InterlockedOr(&g_seenPairs[lo],bit)&bit))
                    Log("halo2 collision: player pair skipped slots=%lu/%lu",lo,hi);
                return;
            }
        } __except(EXCEPTION_EXECUTE_HANDLER) {
            if (!InterlockedExchange(&g_contactFault,1))
                Log("halo2 collision: invalid contact data, keeping original contact");
        }
    }
    g_contactOriginal(self,event);
}

// Use the update-specific codec so both datagrams and fragments carry the
// option. Encode from a copy, never change the host's queue or record number.
static void H2WriteTagged(void* bits,int size,const void* message) {
    alignas(16) uint8_t copy[0x1450];
    memcpy(copy,message,sizeof(copy));
    uint32_t number=h2contact::get<uint32_t>(copy,0);
    if (h2contact::mark(number)) memcpy(copy,&number,4);
    g_updateWrite(bits,size,copy);
}
static void H2UpdateWrite(void* bits,int size,const void* message) {
    if (g_contactRole==1 && g_passPlayers && size==0x1450 && message)
        H2WriteTagged(bits,size,message);
    else g_updateWrite(bits,size,message);
}
static unsigned char H2UpdateRead(void* bits,int size,void* message) {
    const auto ok=g_updateRead(bits,size,message);
    if (ok && size==0x1450 && message && g_contactRole==2) {
        auto data=(uint8_t*)message;
        uint32_t number=h2contact::get<uint32_t>(data,0);
        const bool pass=h2contact::unmark(number);
        if (pass) memcpy(data,&number,4);
        const uint32_t snapshot=h2contact::get<uint32_t>(data,HQ_XB_MSG_NUMBER);
        InterlockedExchange64(&g_passNumbers[snapshot & (HQ_XB_SLOTS-1)],pass ? (LONG64)snapshot : -1);
    }
    return ok;
}
static void H2ContactPush(uint32_t snapshot) {
    if (g_contactRole!=2 || g_passPlayers) return;
    auto& entry=g_passNumbers[snapshot & (HQ_XB_SLOTS-1)];
    if (InterlockedCompareExchange64(&entry,0,0)==(LONG64)snapshot)
        InterlockedExchange(&g_passPlayers,1); // constant until game stop
    if (g_passPlayers || !g_contactSeen) {
        g_contactSeen=1;
        Log("halo2 collision: guest snapshot=%u passPlayers=%d",snapshot,(int)g_passPlayers);
    }
}
